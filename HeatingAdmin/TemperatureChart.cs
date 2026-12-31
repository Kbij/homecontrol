using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using System.Windows.Forms;
using System.Windows.Forms.DataVisualization.Charting;

namespace HeatingAdmin
{
    /// <summary>
    /// History of one room: the measured and the set temperature as lines, and a band at the bottom
    /// that shows when the heater was on.
    /// </summary>
    public class TemperatureChart : Chart
    {
        private const int MAX_POINTS = 500;   // the server averages the measurements to at most this number
        private static readonly Color INK = Color.FromArgb(0x19, 0x19, 0x19);
        private static readonly Color SECONDARY_INK = Color.FromArgb(0x66, 0x66, 0x66);
        private static readonly Color GRID = Color.FromArgb(0xE6, 0xE6, 0xE6);
        private static readonly Color LINE = Color.FromArgb(0x25, 0x7D, 0xE0);
        private static readonly Color SET_LINE = Color.FromArgb(0x66, 0x66, 0x66);
        private static readonly Color HEATER = Color.FromArgb(0xF4, 0x72, 0x30);
        private static readonly Color HEATER_OFF = Color.FromArgb(0xEE, 0xEE, 0xEE);
        private const int HEATER_BAND_HEIGHT = 12;

        private readonly ChartArea mArea = new ChartArea("temperature");
        private readonly Series mSeries = new Series("Measured");
        private readonly Series mSetSeries = new Series("Set");
        private readonly Legend mLegend = new Legend();
        private readonly Title mTitle = new Title();
        private readonly ToolTip mToolTip = new ToolTip();
        private List<HistoryPoint> mPoints = new List<HistoryPoint>();
        private TimeSpan mMaxGap;
        private HistoryPoint mHoverPoint;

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
            ChartAreas.Add(mArea);

            mSetSeries.ChartType = SeriesChartType.StepLine;
            mSetSeries.Color = SET_LINE;
            mSeries.ChartType = SeriesChartType.Line;
            mSeries.Color = LINE;
            foreach (Series series in new[] { mSetSeries, mSeries })
            {
                series.XValueType = ChartValueType.DateTime;
                series.BorderWidth = 2;
                series.EmptyPointStyle.Color = Color.Transparent;
                series.EmptyPointStyle.MarkerStyle = MarkerStyle.None;
                Series.Add(series);
            }

            mLegend.Docking = Docking.Top;
            mLegend.Alignment = StringAlignment.Far;
            mLegend.LegendStyle = LegendStyle.Row;
            mLegend.ForeColor = SECONDARY_INK;
            mLegend.Font = new Font("Segoe UI", 8.5f);
            mLegend.CustomItems.Add(new LegendItem("Heater on", HEATER, "") { BorderColor = Color.Transparent });
            Legends.Add(mLegend);
            PostPaint += OnPostPaint;

            Clear("");
        }

        public void Clear(string title)
        {
            HideHover();
            mTitle.Text = title;
            mPoints = new List<HistoryPoint>();
            mSeries.Points.Clear();
            mSetSeries.Points.Clear();
            mArea.Visible = false;
            mLegend.Enabled = false;
        }

        public void Show(string roomName, int minutes, List<HistoryPoint> points)
        {
            Clear(points.Count == 0 ? roomName + ": no measurements in this period" : roomName);
            if (points.Count == 0) return;

            // Don't draw a line over a period without measurements
            mPoints = points;
            mMaxGap = TimeSpan.FromSeconds(Math.Max(300, 3 * minutes * 60.0 / MAX_POINTS));
            AddPoints(mSeries, point => point.Temperature);
            AddPoints(mSetSeries, point => point.SetTemperature);

            // Show at least 2 degrees, so that small variations don't look dramatic
            double min = points.Min(point => Math.Min(point.Temperature, point.SetTemperature ?? point.Temperature));
            double max = points.Max(point => Math.Max(point.Temperature, point.SetTemperature ?? point.Temperature));
            double margin = Math.Max(0.2, (2 - (max - min)) / 2);
            min = Math.Floor((min - margin) * 2) / 2;
            max = Math.Ceiling((max + margin) * 2) / 2;
            double interval = max - min <= 4 ? 0.5 : Math.Ceiling((max - min) / 8);
            min = Math.Floor(min / interval) * interval;
            mArea.AxisY.Minimum = min - interval;   // the lowest row is for the heater band
            mArea.AxisY.Maximum = max;
            mArea.AxisY.Interval = interval;

            DateTime now = DateTime.Now;
            mArea.AxisX.Minimum = now.AddMinutes(-minutes).ToOADate();
            mArea.AxisX.Maximum = now.ToOADate();
            mArea.AxisX.LabelStyle.Format = minutes <= 1440 ? "HH:mm" : "d MMM";
            mArea.Visible = true;
            mLegend.Enabled = true;
        }

        private void AddPoints(Series series, Func<HistoryPoint, double?> getValue)
        {
            HistoryPoint previous = null;   // null at the start and after a gap
            foreach (HistoryPoint point in mPoints)
            {
                double? value = getValue(point);
                bool gap = previous != null && (value == null || point.Time - previous.Time > mMaxGap);
                if (gap)
                {
                    series.Points.Add(new DataPoint(previous.Time.AddSeconds(1).ToOADate(), getValue(previous).Value) { IsEmpty = true });
                    previous = null;
                }
                if (value == null) continue;

                // A line needs two points: show a marker for the first one, and remove it when a second follows
                if (previous != null) series.Points[series.Points.Count - 1].MarkerStyle = MarkerStyle.None;
                series.Points.Add(new DataPoint(point.Time.ToOADate(), value.Value)
                {
                    MarkerStyle = previous == null ? MarkerStyle.Circle : MarkerStyle.None, MarkerSize = 6
                });
                previous = point;
            }
        }

        private void OnPostPaint(object sender, ChartPaintEventArgs e)
        {
            if (e.ChartElement != mArea || !mArea.Visible) return;

            DrawHeaterBand(e.ChartGraphics.Graphics);
            DrawHoverLine(e.ChartGraphics.Graphics);
        }

        // Not with CursorX of the chart: that one puts an old image of the chart back after a refresh or resize
        private void DrawHoverLine(Graphics graphics)
        {
            if (mHoverPoint == null) return;
            double time = mHoverPoint.Time.ToOADate();
            if (time < mArea.AxisX.Minimum || time > mArea.AxisX.Maximum) return;

            float x = (float)Math.Round(mArea.AxisX.ValueToPixelPosition(time));
            float top = (float)mArea.AxisY.ValueToPixelPosition(mArea.AxisY.Maximum);
            float bottom = (float)mArea.AxisY.ValueToPixelPosition(mArea.AxisY.Minimum);
            using (var pen = new Pen(SECONDARY_INK)) graphics.DrawLine(pen, x, top, x, bottom);
        }

        private void DrawHeaterBand(Graphics graphics)
        {
            Axis axis = mArea.AxisX;
            float bottom = (float)Math.Round(mArea.AxisY.ValueToPixelPosition(mArea.AxisY.Minimum));
            for (int i = 0; i < mPoints.Count; i++)
            {
                HistoryPoint point = mPoints[i];
                if (point.HeaterOn == null) continue;

                // A measurement counts until the next one. Without a next one the server switches the heater off.
                DateTime end = point.Time.AddSeconds(Room.STALE_SECONDS);
                if (i + 1 < mPoints.Count && mPoints[i + 1].Time - point.Time <= mMaxGap) end = mPoints[i + 1].Time;
                double from = Math.Max(axis.Minimum, point.Time.ToOADate());
                double to = Math.Min(axis.Maximum, end.ToOADate());
                if (to <= from) continue;

                // Whole pixels, otherwise there are thin lines between the measurements
                float left = (float)Math.Round(axis.ValueToPixelPosition(from));
                float right = (float)Math.Round(axis.ValueToPixelPosition(to));
                using (var brush = new SolidBrush(HeaterColor(point.HeaterOn.Value)))
                {
                    // At least one pixel, otherwise a short period disappears
                    graphics.FillRectangle(brush, left, bottom - HEATER_BAND_HEIGHT - 1,
                                           Math.Max(1, right - left), HEATER_BAND_HEIGHT);
                }
            }
        }

        private static Color HeaterColor(double part)
        {
            if (part <= 0) return HEATER_OFF;
            double strength = 0.25 + 0.75 * Math.Min(1, part);   // a small part must still be visible
            return Color.FromArgb(Mix(HEATER_OFF.R, HEATER.R, strength), Mix(HEATER_OFF.G, HEATER.G, strength),
                                  Mix(HEATER_OFF.B, HEATER.B, strength));
        }

        private static int Mix(int from, int to, double part)
        {
            return (int)Math.Round(from + (to - from) * part);
        }

        private static string Describe(HistoryPoint point)
        {
            string text = string.Format("{0:ddd d MMM HH:mm}\nMeasured: {1:0.00} °C", point.Time, point.Temperature);
            if (point.SetTemperature.HasValue) text += string.Format("\nSet: {0:0.0} °C", point.SetTemperature);
            if (point.HeaterOn.HasValue)
            {
                text += "\nHeater: " + (point.HeaterOn <= 0 ? "off" : point.HeaterOn >= 1 ? "on"
                                        : string.Format("on {0:0} % of the time", point.HeaterOn * 100));
            }
            return text;
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            if (!mArea.Visible || mPoints.Count == 0) return;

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

            HistoryPoint nearest = mPoints.OrderBy(point => Math.Abs(point.Time.ToOADate() - x)).First();
            if (nearest == mHoverPoint) return;
            mHoverPoint = nearest;
            Invalidate();
            mToolTip.Show(Describe(nearest), this, e.X + 16, e.Y + 16);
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
            Invalidate();
            mToolTip.Hide(this);
        }
    }
}
