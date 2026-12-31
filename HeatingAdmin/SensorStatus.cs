using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Text;
using System.Text.RegularExpressions;

namespace HeatingAdmin
{
    /// <summary>Asks a sensor itself how it is doing: the status page of firmware/SensorEsp32.</summary>
    public static class SensorStatus
    {
        private const int TIMEOUT_MS = 10000;
        private const int MAX_LENGTH = 1024;
        private const int MAX_HOSTNAME_LENGTH = 32;
        private const string PREFIX = "heating-";
        // U+00C0 to U+00FF without accents, the same table as in the firmware (hostname.cpp)
        private const string LATIN1 = "aaaaaaaceeeeiiiidnooooo-ouuuuy-saaaaaaaceeeeiiiidnooooo-ouuuuy-y";

        /// <summary>
        /// The name of the sensor in the network. The sensor makes the same name from the room name.
        /// </summary>
        /// <param name="serverHost">the sensor is in the same domain as the server: kiosk.lan gives .lan</param>
        public static string GetHost(Room room, string serverHost)
        {
            string host = MakeHostname(room.Name ?? "");
            // Without a usable name the sensor uses the last part of its id
            if (host == null) host = MakeHostname(room.RoomId.Substring(Math.Max(0, room.RoomId.Length - 6)));

            IPAddress address;
            int dot = serverHost.IndexOf('.');
            return dot < 0 || IPAddress.TryParse(serverHost, out address) ? host : host + serverHost.Substring(dot);
        }

        private static string MakeHostname(string name)
        {
            var host = new StringBuilder(PREFIX);
            foreach (char original in name)
            {
                if (host.Length == MAX_HOSTNAME_LENGTH) break;
                char c = '-';
                if (original >= 'A' && original <= 'Z') c = (char)(original - 'A' + 'a');
                else if ((original >= 'a' && original <= 'z') || (original >= '0' && original <= '9')) c = original;
                else if (original >= 0xC0 && original <= 0xFF) c = LATIN1[original - 0xC0];
                if (c != '-' || host[host.Length - 1] != '-') host.Append(c);
            }
            return host.Length == PREFIX.Length ? null : host.ToString().TrimEnd('-');
        }

        /// <summary>Returns a text for the user, also when the sensor doesn't answer. Blocks for some seconds.</summary>
        public static string Read(string host)
        {
            try
            {
                var request = (HttpWebRequest)WebRequest.Create("http://" + host + "/status");
                request.Proxy = null;
                request.KeepAlive = false;
                request.AllowAutoRedirect = false;
                request.Timeout = TIMEOUT_MS;
                request.ReadWriteTimeout = TIMEOUT_MS;
                using (WebResponse response = request.GetResponse())
                using (var reader = new StreamReader(response.GetResponseStream(), Encoding.UTF8))
                {
                    var buffer = new char[MAX_LENGTH];
                    int length = reader.ReadBlock(buffer, 0, buffer.Length);
                    return Describe(new string(buffer, 0, length)) ?? host + " gave an unknown answer";
                }
            }
            catch (WebException ex)
            {
                var response = ex.Response as HttpWebResponse;
                if (response != null)
                {
                    HttpStatusCode code = response.StatusCode;
                    response.Close();
                    return code == HttpStatusCode.NotFound ? host + " has old firmware without status"
                                                           : host + " gave error " + (int)code;
                }
                if (ex.Status == WebExceptionStatus.NameResolutionFailure)
                {
                    return host + " is unknown in the network. After a new room name, restart the sensor.";
                }
                return host + (ex.Status == WebExceptionStatus.Timeout ? " doesn't answer" : " is not reachable: " + ex.Message);
            }
            catch (IOException ex)
            {
                return host + " is not reachable: " + ex.Message;
            }
        }

        private static string Describe(string text)
        {
            int? uptime = Find(text, @"^uptime: (\d+) s");
            int? reason = Find(text, @"^reset reason: (\d+)");
            int? rssi = Find(text, @"^wifi rssi: (-?\d+) dBm");
            int? disconnects = Find(text, @"^wifi disconnects: (\d+)");
            if (uptime == null || reason == null || rssi == null || disconnects == null) return null;

            string quality = rssi > -70 ? "good" : rssi >= -80 ? "weak" : "unreliable";
            string signal = rssi == 0 ? "unknown" : rssi + " dBm (" + quality + ")";   // 0: just disconnected
            return string.Format("Wifi signal {0}   •   Connection lost {1}×   •   Running for {2}   •   Last start: {3}",
                                 signal, disconnects, FormatDuration(uptime.Value), DescribeReset(reason.Value));
        }

        private static int? Find(string text, string pattern)
        {
            int value;
            Match match = Regex.Match(text, pattern, RegexOptions.Multiline);
            return match.Success && int.TryParse(match.Groups[1].Value, out value) ? value : (int?)null;
        }

        private static string FormatDuration(int seconds)
        {
            return seconds < 120 ? seconds + " s" : seconds < 7200 ? seconds / 60 + " min"
                 : seconds < 172800 ? seconds / 3600 + " hours" : seconds / 86400 + " days";
        }

        // esp_reset_reason_t of ESP-IDF
        private static string DescribeReset(int reason)
        {
            if (reason == 1) return "power on";
            if (reason == 3) return "restart by the firmware";
            if (new[] { 4, 5, 6, 7, 15 }.Contains(reason)) return "crash";
            if (reason == 9 || reason == 14) return "power dip";
            if (reason == 11) return "USB";
            return "reason " + reason;
        }
    }
}
