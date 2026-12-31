using System;

namespace HeatingAdmin
{
    public class HistoryPoint
    {
        public HistoryPoint(DateTime time, double temperature)
        {
            Time = time;
            Temperature = temperature;
        }

        /// <summary>Local time</summary>
        public DateTime Time { get; private set; }
        public double Temperature { get; private set; }
    }
}
