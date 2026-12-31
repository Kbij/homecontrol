using System;

namespace HeatingAdmin
{
    public class HistoryPoint
    {
        public HistoryPoint(DateTime time, double temperature, double? setTemperature, double? heaterOn)
        {
            Time = time;
            Temperature = temperature;
            SetTemperature = setTemperature;
            HeaterOn = heaterOn;
        }

        /// <summary>Local time</summary>
        public DateTime Time { get; private set; }
        public double Temperature { get; private set; }
        /// <summary>null when unknown</summary>
        public double? SetTemperature { get; private set; }
        /// <summary>Part of the time that the heater was on, 0 to 1. null when unknown</summary>
        public double? HeaterOn { get; private set; }
    }
}
