using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;

namespace HeatingAdmin
{
    /// <summary>
    /// Connection with the heating server: TCP, one JSON object per line.
    /// Reconnects automatically. All events are raised on the thread that called Start().
    /// </summary>
    public sealed class HeatingClient : IDisposable
    {
        private const int CONNECT_TIMEOUT_MS = 5000;
        private const int RECONNECT_DELAY_MS = 5000;
        private const int PING_INTERVAL_MS = 30000;
        private const int SEND_TIMEOUT_MS = 5000;
        // The server answers every ping, so a longer silence means that the connection is lost
        private const int RECEIVE_TIMEOUT_MS = PING_INTERVAL_MS + 10000;
        private const int MAX_LINE_LENGTH = 64 * 1024;

        private readonly string mHost;
        private readonly int mPort;
        private readonly ManualResetEvent mStop = new ManualResetEvent(false);
        private readonly object mSendLock = new object();
        private NetworkStream mStream;   // null when not connected, protected by mSendLock
        private SynchronizationContext mContext;
        private int mLastRequestId;

        public HeatingClient(string host, int port)
        {
            mHost = host;
            mPort = port;
        }

        /// <summary>Connected (null), or the reason why there is no connection</summary>
        public event Action<string> ConnectionChanged;
        public event Action<List<Room>> RoomsReceived;
        /// <summary>Request id and points, oldest first</summary>
        public event Action<int, List<HistoryPoint>> HistoryReceived;
        /// <summary>The server refused a request</summary>
        public event Action<string> ErrorReceived;

        public void Start()
        {
            mContext = SynchronizationContext.Current;
            new Thread(Run) { IsBackground = true, Name = "HeatingClient" }.Start();
        }

        public void Dispose()
        {
            mStop.Set();
            CloseStream();
        }

        public bool SendSetTemperature(string roomId, decimal temperature)
        {
            return Send(new Dictionary<string, object>
            {
                { "type", "setTemperature" }, { "roomId", roomId }, { "setTemperature", temperature }
            });
        }

        /// <param name="changes">"name" and/or "heaterOutput"; the server keeps what is not mentioned</param>
        public bool SendSetRoom(string roomId, IDictionary<string, object> changes)
        {
            var message = new Dictionary<string, object>(changes);
            message["type"] = "setRoom";
            message["roomId"] = roomId;
            return Send(message);
        }

        /// <summary>Replaces the complete schedule of the room</summary>
        public bool SendSetSchedule(string roomId, IEnumerable<ScheduleEntry> schedule, bool withDays)
        {
            return Send(new Dictionary<string, object>
            {
                { "type", "setSchedule" }, { "roomId", roomId },
                { "schedule", schedule.Select(entry => entry.ToJson(withDays)).ToList() }
            });
        }

        /// <summary>The server keeps the schedule and the set temperature when it is switched off</summary>
        public bool SendSetScheduleEnabled(string roomId, bool enabled)
        {
            return Send(new Dictionary<string, object>
            {
                { "type", "setScheduleEnabled" }, { "roomId", roomId }, { "enabled", enabled }
            });
        }

        /// <returns>The id that comes back in HistoryReceived</returns>
        public int RequestHistory(string roomId, int minutes)
        {
            int requestId = ++mLastRequestId;
            Send(new Dictionary<string, object>
            {
                { "type", "history" }, { "requestId", requestId }, { "roomId", roomId }, { "minutes", minutes }
            });
            return requestId;
        }

        private void Run()
        {
            while (!mStop.WaitOne(0))
            {
                string reason;
                try
                {
                    using (var client = new TcpClient())
                    {
                        Connect(client);
                        using (new Timer(state => SendType("ping"), null, PING_INTERVAL_MS, PING_INTERVAL_MS))
                        {
                            ReadMessages(client.GetStream());
                        }
                    }
                    reason = "connection closed by the server";
                }
                catch (Exception ex) when (ex is IOException || ex is SocketException || ex is TimeoutException ||
                                           ex is ObjectDisposedException || ex is InvalidOperationException ||
                                           ex is InvalidDataException)
                {
                    reason = ex.Message;
                }
                CloseStream();
                Raise(() => ConnectionChanged?.Invoke(reason));
                mStop.WaitOne(RECONNECT_DELAY_MS);
            }
        }

        private void Connect(TcpClient client)
        {
            IAsyncResult result = client.BeginConnect(mHost, mPort, null, null);
            if (!result.AsyncWaitHandle.WaitOne(CONNECT_TIMEOUT_MS)) throw new TimeoutException("no answer");
            client.EndConnect(result);

            NetworkStream stream = client.GetStream();
            stream.ReadTimeout = RECEIVE_TIMEOUT_MS;
            stream.WriteTimeout = SEND_TIMEOUT_MS;
            lock (mSendLock)
            {
                mStream = stream;
            }
            Raise(() => ConnectionChanged?.Invoke(null));
            SendType("subscribe");
        }

        private void ReadMessages(NetworkStream stream)
        {
            var buffer = new byte[4096];
            var line = new MemoryStream();
            int count;
            while ((count = stream.Read(buffer, 0, buffer.Length)) > 0)
            {
                for (int i = 0; i < count; i++)
                {
                    if (buffer[i] == '\n')
                    {
                        ProcessLine(Encoding.UTF8.GetString(line.GetBuffer(), 0, (int)line.Length));
                        line.SetLength(0);
                    }
                    else
                    {
                        if (line.Length >= MAX_LINE_LENGTH) throw new InvalidDataException("received line is too long");
                        line.WriteByte(buffer[i]);
                    }
                }
            }
        }

        private void ProcessLine(string line)
        {
            try
            {
                var json = new JavaScriptSerializer().DeserializeObject(line) as Dictionary<string, object>;
                object type = null;
                if (json != null) json.TryGetValue("type", out type);
                switch (type as string)
                {
                    case "rooms":
                        List<Room> rooms = Objects(json["rooms"]).Select(room => new Room(room)).ToList();
                        Raise(() => RoomsReceived?.Invoke(rooms));
                        break;
                    case "history":
                        int requestId = Convert.ToInt32(json["requestId"], CultureInfo.InvariantCulture);
                        List<HistoryPoint> points = Objects(json["points"]).Select(ToHistoryPoint).ToList();
                        Raise(() => HistoryReceived?.Invoke(requestId, points));
                        break;
                    case "error":
                        object message;
                        json.TryGetValue("message", out message);
                        Raise(() => ErrorReceived?.Invoke(message as string ?? "unknown error"));
                        break;
                    // Other types: pong, or a message of a newer server
                }
            }
            catch (Exception ex) when (ex is ArgumentException || ex is InvalidOperationException ||
                                       ex is KeyNotFoundException || ex is FormatException ||
                                       ex is InvalidCastException || ex is OverflowException)
            {
                throw new InvalidDataException("invalid message received: " + ex.Message, ex);
            }
        }

        private static IEnumerable<Dictionary<string, object>> Objects(object array)
        {
            return ((IEnumerable)array).Cast<Dictionary<string, object>>();
        }

        private static HistoryPoint ToHistoryPoint(Dictionary<string, object> json)
        {
            long seconds = Convert.ToInt64(json["t"], CultureInfo.InvariantCulture);
            return new HistoryPoint(DateTimeOffset.FromUnixTimeSeconds(seconds).LocalDateTime,
                                    Convert.ToDouble(json["v"], CultureInfo.InvariantCulture),
                                    OptionalDouble(json, "s"), OptionalDouble(json, "h"));
        }

        private static double? OptionalDouble(Dictionary<string, object> json, string key)
        {
            object value;
            if (!json.TryGetValue(key, out value) || value == null) return null;
            return Convert.ToDouble(value, CultureInfo.InvariantCulture);
        }

        private bool SendType(string type)
        {
            return Send(new Dictionary<string, object> { { "type", type } });
        }

        private bool Send(Dictionary<string, object> message)
        {
            byte[] data = Encoding.UTF8.GetBytes(new JavaScriptSerializer().Serialize(message) + "\n");
            lock (mSendLock)
            {
                if (mStream == null) return false;
                try
                {
                    mStream.Write(data, 0, data.Length);
                    return true;
                }
                catch (Exception ex) when (ex is IOException || ex is ObjectDisposedException)
                {
                    // Also ends the blocking read, which starts the reconnect
                    mStream.Close();
                    mStream = null;
                    return false;
                }
            }
        }

        private void CloseStream()
        {
            lock (mSendLock)
            {
                if (mStream != null) mStream.Close();
                mStream = null;
            }
        }

        private void Raise(Action action)
        {
            mContext.Post(state =>
            {
                if (!mStop.WaitOne(0)) action();
            }, null);
        }
    }
}
