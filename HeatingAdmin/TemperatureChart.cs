using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using System.Windows.Forms;
using System.Windows.Forms.DataVisualization.Charting;

namespace HeatingAdmin
{
    /// <summary>Line chart with the temperature history of one room.</summary>
    public class TemperatureChart : Chart
    {
        private const int MAX_POINTS = 500;   // the server averages the measurements to at most this number
        private static readonly Color INK = Color.FromArgb(0x19, 0x19, 0x19);
        private static readonly Color SECONDARY_INK = Color.FromArgb(0x66, 0x66, 0x66);
        private static readonly Color GRID = Color.FromArgb(0xE6, 0xE6, 0xE6);
        private static readonly Color LINE = Color.FromArgb(0x25, 0x7D, 0xE0);

        private readonly ChartArea mArea = new ChartArea("temperature");
        private readonly Series mSeries = new Series("temperature");
        private readonly Title mTitle = new Title();
        private readonly ToolTip mToolTip = new ToolTip();
        private DataPoint mHoverPoint;

        public TemperatureChart()
        {
            BackColor = Color.White;
            AccessibleName = "Temperature history";

            mTitle.Alignment = ContentAlignment.TopLeft;
            mTitle.ForeColor = INK;
            mTitle.Font = new Font("Segoe UI", 10f);
            Titles.Add(mTitle);

            foreach (Axis axis in new[] { mArea.AxisX, mArea.AxisY })
            {
                axis.LineColor = GRID;
                axis.MajorGrid.LineColor = GRID;
                axis.MajorTickMark.Enabled = false;
                axis.LabelStyle.ForeColor = SECONDARY_INK;
                axis.LabelStyle.Font = new Font("Segoe UI", 8.5f);
            }
            mArea.AxisX.MajorGrid.Enabled = false;
            mArea.AxisY.LabelStyle.Format = "0.# °C";
            mArea.CursorX.LineColor = SECONDARY_INK;
            mArea.CursorX.IntervalType = DateTimeIntervalType.Seconds;
            ChartAreas.Add(mArea);

            mSeries.ChartType = SeriesChartType.Line;
            mSeries.XValueType = ChartValueType.DateTime;
            mSeries.Color = LINE;
            mSeries.BorderWidth = 2;
            mSeries.EmptyPointStyle.Color = Color.Transparent;
            Series.Add(mSeries);

            Clear("");
        }

        public void Clear(string title)
        {
            HideHover();
            mTitle.Text = title;
            mSeries.Points.Clear();
            mArea.Visible = false;
        }

        public void Show(string roomName, int minutes, List<HistoryPoint> points)
        {
            Clear(points.Count == 0 ? roomName + ": no measurements in this period" : roomName);
            if (points.Count == 0) return;

            // Don't draw a line over a period without measurements
            TimeSpan maxGap = TimeSpan.FromSeconds(Math.Max(300, 3 * minutes * 60.0 / MAX_POINTS));
            HistoryPoint previous = null;
            foreach (HistoryPoint point in points)
            {
                if (previous != null && point.Time - previous.Time > maxGap)
                {
                    mSeries.Points.Add(new DataPoint(previous.Time.AddSeconds(1).ToOADate(), previous.Temperature) { IsEmpty = true });
                }
                mSeries.Points.AddXY(point.Time, point.Temperature);
                previous = point;
            }

            // Show at least 2 degrees, so that small variations don't look dramatic
            double min = points.Min(point => point.Temperature);
            double max = points.Max(point => point.Temperature);
            double margin = Math.Max(0.2, (2 - (max - min)) / 2);
            min = Math.Floor((min - margin) * 2) / 2;
            max = Math.Ceiling((max + margin) * 2) / 2;
            mArea.AxisY.Minimum = min;
            mArea.AxisY.Maximum = max;
            mArea.AxisY.Interval = max - min <= 4 ? 0.5 : Math.Ceiling((max - min) / 8);

            DateTime now = DateTime.Now;
            mArea.AxisX.Minimum = now.AddMinutes(-minutes).ToOADate();
            mArea.AxisX.Maximum = now.ToOADate();
            mArea.AxisX.LabelStyle.Format = minutes <= 1440 ? "HH:mm" : "d MMM";
            mArea.Visible = true;
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            if (!mArea.Visible || mSeries.Points.Count == 0) return;

            double x;
            try
            {
                x = mArea.AxisX.PixelPositionToValue(e.X);
            }
            catch (Exception ex) when (ex is ArgumentException || ex is InvalidOperationException)
            {
                return;   // the chart is not painted yet, or the mouse is outside of it
            }
            if (double.IsNaN(x)) return;

            DataPoint nearest = mSeries.Points.Where(point => !point.IsEmpty)
                                              .OrderBy(point => Math.Abs(point.XValue - x)).First();
            if (nearest == mHoverPoint) return;
            mHoverPoint = nearest;
            mArea.CursorX.Position = nearest.XValue;
            mToolTip.Show(string.Format("{0:0.00} °C\n{1:ddd d MMM HH:mm}", nearest.YValues[0], DateTime.FromOADate(nearest.XValue)),
                          this, e.X + 16, e.Y + 16);
        }

        protected override void OnMouseLeave(EventArgs e)
        {
            base.OnMouseLeave(e);
            HideHover();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing) mToolTip.Dispose();
            base.Dispose(disposing);
        }

        private void HideHover()
        {
            mHoverPoint = null;
            mArea.CursorX.Position = double.NaN;
            mToolTip.Hide(this);
        }
    }
}
