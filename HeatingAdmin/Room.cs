using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.Linq;

namespace HeatingAdmin
{
    /// <summary>The state of one room, as received from the server.</summary>
    public class Room
    {
        /// <summary>The server switches the heater off when there is no measurement for this long.</summary>
        public const int STALE_SECONDS = 120;

        private readonly Stopwatch mSinceReceived = Stopwatch.StartNew();
        private readonly double? mReceivedAgeSeconds;

        public Room(IDictionary<string, object> json)
        {
            RoomId = Convert.ToString(Get(json, "roomId"), CultureInfo.InvariantCulture);
            Name = Get(json, "name") as string;
            Temperature = ToDouble(Get(json, "temperature"));
            mReceivedAgeSeconds = ToDouble(Get(json, "ageSeconds"));
            SetTemperature = ToDouble(Get(json, "setTemperature"));
            HeaterOn = Get(json, "heaterOn") as bool? ?? false;
            HeaterOutput = (int?)ToDouble(Get(json, "heaterOutput"));
            Learning = Get(json, "learning") as bool?;
            ScheduleEnabled = Get(json, "scheduleEnabled") as bool?;
            var schedule = Get(json, "schedule") as IEnumerable;
            if (schedule != null)
            {
                Schedule = schedule.Cast<IDictionary<string, object>>().Select(entry => new ScheduleEntry(entry)).ToList();
            }
        }

        public string RoomId { get; private set; }
        /// <summary>null when the room has no name yet</summary>
        public string Name { get; private set; }
        /// <summary>null when there is no measurement yet</summary>
        public double? Temperature { get; private set; }
        public double? SetTemperature { get; private set; }
        public bool HeaterOn { get; private set; }
        /// <summary>null when the room doesn't control a relay</summary>
        public int? HeaterOutput { get; private set; }
        /// <summary>True while the PID controller measures how the room reacts. null when unknown</summary>
        public bool? Learning { get; private set; }
        /// <summary>Sorted by time, empty without schedule. null when the server doesn't support it</summary>
        public List<ScheduleEntry> Schedule { get; private set; }
        /// <summary>null when the server doesn't support switching the schedule off, nor days in the schedule</summary>
        public bool? ScheduleEnabled { get; private set; }

        public string DisplayName
        {
            get { return string.IsNullOrEmpty(Name) ? RoomId : Name; }
        }

        /// <summary>
        /// Age of the measurement. The server only sends changes, so the time since then is added here.
        /// </summary>
        public double? AgeSeconds
        {
            get { return mReceivedAgeSeconds + mSinceReceived.Elapsed.TotalSeconds; }
        }

        public bool IsStale
        {
            get { return !(AgeSeconds < STALE_SECONDS); }
        }

        private static object Get(IDictionary<string, object> json, string key)
        {
            object value;
            return json.TryGetValue(key, out value) ? value : null;
        }

        private static double? ToDouble(object value)
        {
            return value == null ? (double?)null : Convert.ToDouble(value, CultureInfo.InvariantCulture);
        }
    }
}
