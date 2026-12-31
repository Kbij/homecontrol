using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;

namespace HeatingAdmin
{
    /// <summary>From this time of the day the room gets this set temperature, on these days.</summary>
    public class ScheduleEntry
    {
        public const int MAX_COUNT = 50;
        /// <summary>For a server that doesn't know days yet</summary>
        public const int MAX_COUNT_WITHOUT_DAYS = 24;
        /// <summary>Day 1 is Monday, day 7 is Sunday</summary>
        public static readonly string[] DAY_NAMES = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };
        private static readonly int[] ALL_DAYS = { 1, 2, 3, 4, 5, 6, 7 };
        public const decimal MIN_TEMPERATURE = 10;
        public const decimal MAX_TEMPERATURE = 26;
        private const string TIME_FORMAT = @"hh\:mm";

        /// <param name="days">null for every day</param>
        public ScheduleEntry(IEnumerable<int> days, TimeSpan time, decimal temperature)
        {
            Days = (days ?? ALL_DAYS).OrderBy(day => day).ToArray();
            Time = time;
            Temperature = temperature;
        }

        public ScheduleEntry(IDictionary<string, object> json)
            : this(ParseDays(json),
                   TimeSpan.ParseExact(Convert.ToString(json["time"], CultureInfo.InvariantCulture), TIME_FORMAT,
                                       CultureInfo.InvariantCulture),
                   Convert.ToDecimal(json["setTemperature"], CultureInfo.InvariantCulture))
        {
        }

        public int[] Days { get; private set; }
        /// <summary>Local time of the server</summary>
        public TimeSpan Time { get; private set; }
        public decimal Temperature { get; private set; }

        public string TimeText
        {
            get { return Time.ToString(TIME_FORMAT, CultureInfo.InvariantCulture); }
        }

        /// <summary>For example "Mon-Fri" or "Mon, Wed", empty for every day</summary>
        public string DaysText
        {
            get
            {
                if (Days.Length == ALL_DAYS.Length) return "";
                bool range = Days.Length > 1 && Days[Days.Length - 1] - Days[0] == Days.Length - 1;
                return range ? DayName(Days[0]) + "-" + DayName(Days[Days.Length - 1]) : string.Join(", ", Days.Select(DayName));
            }
        }

        public bool Overlaps(ScheduleEntry other)
        {
            return Time == other.Time && Days.Intersect(other.Days).Any();
        }

        /// <param name="withDays">false for a server that doesn't know days yet</param>
        public Dictionary<string, object> ToJson(bool withDays)
        {
            var json = new Dictionary<string, object> { { "time", TimeText }, { "setTemperature", Temperature } };
            if (withDays) json["days"] = Days;
            return json;
        }

        private static string DayName(int day)
        {
            return DAY_NAMES[day - 1];
        }

        private static IEnumerable<int> ParseDays(IDictionary<string, object> json)
        {
            object value;
            if (!json.TryGetValue("days", out value) || value == null) return null;
            int[] days = ((IEnumerable)value).Cast<object>().Select(day => Convert.ToInt32(day, CultureInfo.InvariantCulture)).ToArray();
            if (days.Any(day => day < 1 || day > 7)) throw new FormatException("invalid day");
            return days;
        }
    }
}
