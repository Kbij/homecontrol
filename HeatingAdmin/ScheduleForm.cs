using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.Linq;
using System.Windows.Forms;

namespace HeatingAdmin
{
    /// <summary>Edits the schedule of one room. Nothing is sent before Save.</summary>
    public class ScheduleForm : Form
    {
        private const int TIME_COLUMN = 0;
        private const int TEMPERATURE_COLUMN = 1;
        private const int FIRST_DAY_COLUMN = 2;

        private readonly Func<List<ScheduleEntry>, bool> mSave;
        private readonly bool mWithDays;
        private readonly DataGridView mGrid = new DataGridView();
        private readonly Button mRemove = new Button { Text = "Remove time", AutoSize = true };
        private readonly Button mSaveButton = new Button { Text = "Save", AutoSize = true };
        private readonly Button mCancel = new Button { Text = "Cancel", AutoSize = true, DialogResult = DialogResult.Cancel };
        private readonly Label mError = new Label { AutoSize = true, ForeColor = Color.FromArgb(0xB4, 0x23, 0x18) };

        /// <param name="withDays">false when the server only knows a schedule that is the same every day</param>
        /// <param name="save">returns false when the schedule is not sent; the window then stays open</param>
        public ScheduleForm(string roomName, IEnumerable<ScheduleEntry> schedule, bool withDays,
                            Func<List<ScheduleEntry>, bool> save)
        {
            mWithDays = withDays;
            mSave = save;
            BuildLayout(roomName);
            foreach (ScheduleEntry entry in schedule)
            {
                DataGridViewRow row = mGrid.Rows[mGrid.Rows.Add(entry.TimeText, entry.Temperature.ToString("0.0"))];
                SetDays(row, entry.Days);
            }
            mGrid.DefaultValuesNeeded += (sender, e) => SetDays(e.Row, Enumerable.Range(1, ScheduleEntry.DAY_NAMES.Length));

            mGrid.CellEndEdit += (sender, e) => FormatCell(mGrid.Rows[e.RowIndex].Cells[e.ColumnIndex]);
            mRemove.Click += (sender, e) => RemoveRow();
            mSaveButton.Click += (sender, e) => Save();
        }

        private void BuildLayout(string roomName)
        {
            SuspendLayout();
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            Font = new Font("Segoe UI", 9.5f);
            Text = "Schedule - " + roomName;
            ClientSize = new Size(mWithDays ? 620 : 380, 440);
            MinimumSize = new Size(340, 320);
            StartPosition = FormStartPosition.CenterParent;
            ShowInTaskbar = false;
            MinimizeBox = false;
            MaximizeBox = false;
            BackColor = Color.White;
            CancelButton = mCancel;

            mGrid.Dock = DockStyle.Fill;
            mGrid.BackgroundColor = Color.White;
            mGrid.RowHeadersVisible = false;
            mGrid.MultiSelect = false;
            mGrid.AllowUserToResizeRows = false;
            mGrid.EditMode = DataGridViewEditMode.EditOnEnter;
            mGrid.AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill;
            mGrid.AutoSizeRowsMode = DataGridViewAutoSizeRowsMode.AllCells;
            mGrid.ColumnHeadersHeightSizeMode = DataGridViewColumnHeadersHeightSizeMode.AutoSize;
            mGrid.Columns.Add("time", "From (hh:mm)");
            mGrid.Columns.Add("temperature", "Set temperature (°C)");
            if (mWithDays)
            {
                foreach (string day in ScheduleEntry.DAY_NAMES)
                {
                    mGrid.Columns.Add(new DataGridViewCheckBoxColumn { Name = day, HeaderText = day, FillWeight = 40 });
                }
            }
            foreach (DataGridViewColumn column in mGrid.Columns) column.SortMode = DataGridViewColumnSortMode.NotSortable;

            var help = new Label
            {
                AutoSize = true, Margin = new Padding(3, 3, 3, 8),
                Text = (mWithDays ? "A temperature stays valid until the next time in the schedule, also when that is some days later. "
                                  : "The same every day. The last time stays valid until the first time of the next day. ") +
                       "Type a new time in the empty row."
            };
            var buttons = new FlowLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, Margin = new Padding(0, 6, 0, 0) };
            buttons.Controls.AddRange(new Control[] { mSaveButton, mCancel, mRemove });

            var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 4, Padding = new Padding(8) };
            layout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.Controls.Add(help, 0, 0);
            layout.Controls.Add(mGrid, 0, 1);
            layout.Controls.Add(mError, 0, 2);
            layout.Controls.Add(buttons, 0, 3);
            Controls.Add(layout);
            ResumeLayout(true);
        }

        private void RemoveRow()
        {
            mGrid.EndEdit();
            DataGridViewRow row = mGrid.CurrentRow;
            if (row != null && !row.IsNewRow) mGrid.Rows.Remove(row);
            mError.Text = "";
        }

        private void Save()
        {
            mGrid.EndEdit();
            mError.Text = "";
            var schedule = new List<ScheduleEntry>();
            foreach (DataGridViewRow row in mGrid.Rows)
            {
                string timeText = CellText(row, TIME_COLUMN);
                string temperatureText = CellText(row, TEMPERATURE_COLUMN);
                if (timeText.Length == 0 && temperatureText.Length == 0) continue;

                TimeSpan time;
                decimal temperature;
                if (!TryParseTime(timeText, out time))
                {
                    ShowError(row, TIME_COLUMN, "Type a time from 00:00 to 23:59");
                    return;
                }
                if (!TryParseTemperature(temperatureText, out temperature))
                {
                    ShowError(row, TEMPERATURE_COLUMN, string.Format("Type a temperature from {0} to {1}",
                              ScheduleEntry.MIN_TEMPERATURE, ScheduleEntry.MAX_TEMPERATURE));
                    return;
                }
                IEnumerable<int> days = GetDays(row);
                if (days != null && !days.Any())
                {
                    ShowError(row, FIRST_DAY_COLUMN, "Choose at least one day");
                    return;
                }
                var newEntry = new ScheduleEntry(days, time, temperature);
                if (schedule.Any(newEntry.Overlaps))
                {
                    ShowError(row, TIME_COLUMN, "This time is already in the schedule" + (mWithDays ? " on the same day" : ""));
                    return;
                }
                schedule.Add(newEntry);
            }
            int maxCount = mWithDays ? ScheduleEntry.MAX_COUNT : ScheduleEntry.MAX_COUNT_WITHOUT_DAYS;
            if (schedule.Count > maxCount)
            {
                mError.Text = "At most " + maxCount + " times are possible";
                return;
            }

            if (mSave(schedule.OrderBy(entry => entry.Time).ThenBy(entry => entry.Days[0]).ToList())) DialogResult = DialogResult.OK;
            else mError.Text = "Not sent, there is no connection";
        }

        private void SetDays(DataGridViewRow row, IEnumerable<int> days)
        {
            if (!mWithDays) return;
            for (int i = 0; i < ScheduleEntry.DAY_NAMES.Length; i++) row.Cells[FIRST_DAY_COLUMN + i].Value = days.Contains(i + 1);
        }

        // null without days: every day
        private List<int> GetDays(DataGridViewRow row)
        {
            if (!mWithDays) return null;
            return Enumerable.Range(1, ScheduleEntry.DAY_NAMES.Length)
                             .Where(day => row.Cells[FIRST_DAY_COLUMN + day - 1].Value as bool? == true).ToList();
        }

        private void ShowError(DataGridViewRow row, int column, string message)
        {
            mGrid.CurrentCell = row.Cells[column];
            mError.Text = message;
        }

        // Shows how the typed text is understood; wrong text stays, Save explains what is wrong
        private static void FormatCell(DataGridViewCell cell)
        {
            string text = Convert.ToString(cell.Value);
            TimeSpan time;
            decimal temperature;
            if (cell.ColumnIndex == TIME_COLUMN && TryParseTime(text, out time)) cell.Value = new ScheduleEntry(null, time, 0).TimeText;
            if (cell.ColumnIndex == TEMPERATURE_COLUMN && TryParseTemperature(text, out temperature)) cell.Value = temperature.ToString("0.0");
        }

        private static string CellText(DataGridViewRow row, int column)
        {
            return Convert.ToString(row.Cells[column].Value).Trim();
        }

        private static bool TryParseTime(string text, out TimeSpan time)
        {
            return TimeSpan.TryParseExact(text.Trim(), @"h\:mm", CultureInfo.InvariantCulture, out time);
        }

        // Accepts 20.5 and 20,5
        private static bool TryParseTemperature(string text, out decimal temperature)
        {
            if (!decimal.TryParse(text.Trim().Replace(',', '.'), NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture,
                                  out temperature)) return false;
            temperature = Math.Round(temperature, 1, MidpointRounding.AwayFromZero);
            return temperature >= ScheduleEntry.MIN_TEMPERATURE && temperature <= ScheduleEntry.MAX_TEMPERATURE;
        }
    }
}
