using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace HeatingAdmin
{
    public class MainForm : Form
    {
        private const int OUTPUT_COUNT = 8;
        private const int MAX_NAME_LENGTH = 45;
        private const int HISTORY_REFRESH_SECONDS = 60;
        private const string NO_OUTPUT = "None";

        private static readonly Color STALE_COLOR = Color.FromArgb(0xB4, 0x23, 0x18);
        private static readonly Color HEATER_COLOR = Color.FromArgb(0xFF, 0xA0, 0x5C);
        private static readonly Color INK = Color.FromArgb(0x19, 0x19, 0x19);
        private static readonly Color HEADER_COLOR = Color.FromArgb(0x16, 0x32, 0x4F);
        private static readonly Color HEADER_LINE_COLOR = Color.FromArgb(0xF4, 0x72, 0x30);
        private static readonly Color ACCENT_COLOR = Color.FromArgb(0x23, 0x70, 0xCD);
        private static readonly Color COLUMN_HEADER_COLOR = Color.FromArgb(0xD6, 0xE4, 0xF5);
        private static readonly Color PANEL_COLOR = Color.FromArgb(0xEC, 0xF3, 0xFB);
        private static readonly Color SELECTION_COLOR = Color.FromArgb(0xCC, 0xE3, 0xFD);
        private static readonly Color GRID_LINE_COLOR = Color.FromArgb(0xDD, 0xE5, 0xEE);
        private static readonly Color CONNECTED_COLOR = Color.FromArgb(0x7D, 0xE0, 0x8C);
        private static readonly Color DISCONNECTED_COLOR = Color.FromArgb(0xFF, 0xB4, 0xA8);

        private class Period
        {
            public string Text;
            public int Minutes;
            public override string ToString() { return Text; }
        }

        private readonly HeatingClient mClient;
        private readonly string mServerHost;
        private readonly string mServer;
        private readonly Timer mTimer = new Timer { Interval = 1000 };

        private readonly DataGridView mGrid = new DataGridView();
        private readonly TextBox mName = new TextBox { MaxLength = MAX_NAME_LENGTH, Width = 180 };
        private readonly ComboBox mOutput = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 70 };
        private readonly Button mSaveRoom = new Button { Text = "Save", AutoSize = true };
        private readonly NumericUpDown mSetTemperature = new NumericUpDown
        {
            Minimum = 10, Maximum = 26, Increment = 0.5m, DecimalPlaces = 1, Width = 70
        };
        private readonly Button mSaveTemperature = new Button { Text = "Set", AutoSize = true };
        private readonly ComboBox mPeriod = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 100 };
        private readonly FlowLayoutPanel mEditPanel = new FlowLayoutPanel();
        private readonly Button mEditSchedule = new Button { Text = "Schedule...", AutoSize = true, Enabled = false };
        private readonly CheckBox mScheduleEnabled = new CheckBox
        {
            Text = "On", AutoSize = true, AutoCheck = false, Anchor = AnchorStyles.Left, Enabled = false
        };
        private readonly Label mScheduleLabel = CreateInfoLabel();
        private readonly Button mCheckSensor = new Button { Text = "Check sensor", AutoSize = true, Enabled = false };
        private readonly Label mSensorLabel = CreateInfoLabel();
        private readonly TemperatureChart mChart = new TemperatureChart { Dock = DockStyle.Fill };
        private readonly Label mConnectionLabel = new Label
        {
            Dock = DockStyle.Fill, AutoEllipsis = true, TextAlign = ContentAlignment.MiddleRight
        };
        private readonly ToolStripStatusLabel mMessageLabel = new ToolStripStatusLabel
        {
            Spring = true, TextAlign = ContentAlignment.MiddleLeft, ForeColor = STALE_COLOR
        };

        private List<Room> mRooms = new List<Room>();
        private Room mEditedRoom;          // the values that the edit fields were filled with
        private bool mConnected;
        private bool mUpdatingGrid;
        private int mHistoryRequestId;
        private DateTime mHistoryRequested;

        public MainForm(string host, int port)
        {
            mServerHost = host;
            mServer = host + ":" + port;
            mClient = new HeatingClient(host, port);
            mClient.ConnectionChanged += OnConnectionChanged;
            mClient.RoomsReceived += OnRoomsReceived;
            mClient.HistoryReceived += OnHistoryReceived;
            mClient.ErrorReceived += message => mMessageLabel.Text = "Refused by the server: " + message;

            BuildLayout();

            mGrid.SelectionChanged += (sender, e) => { if (!mUpdatingGrid) SelectRoom(); };
            mSaveRoom.Click += (sender, e) => SaveRoom();
            mSaveTemperature.Click += (sender, e) => SaveTemperature();
            mScheduleEnabled.Click += (sender, e) => SwitchSchedule();
            mEditSchedule.Click += (sender, e) => EditSchedule();
            mCheckSensor.Click += (sender, e) => CheckSensor();
            mPeriod.SelectedIndexChanged += (sender, e) => RequestHistory(true);
            mTimer.Tick += (sender, e) => OnTimer();
            ShowConnection("connecting...");
        }

        protected override void OnLoad(EventArgs e)
        {
            base.OnLoad(e);
            mGrid.RowTemplate.Height = mGrid.Font.Height + LogicalToDeviceUnits(10);
            mClient.Start();
            mTimer.Start();
        }

        protected override void OnFormClosed(FormClosedEventArgs e)
        {
            mTimer.Dispose();
            mClient.Dispose();
            base.OnFormClosed(e);
        }

        private void BuildLayout()
        {
            SuspendLayout();
            AutoScaleDimensions = new SizeF(96, 96);
            AutoScaleMode = AutoScaleMode.Dpi;
            Font = new Font("Segoe UI", 9.5f);
            Text = "Heating admin";
            Icon = Icon.ExtractAssociatedIcon(typeof(MainForm).Assembly.Location);
            ClientSize = new Size(940, 640);
            MinimumSize = new Size(820, 480);
            StartPosition = FormStartPosition.CenterScreen;

            mGrid.Dock = DockStyle.Fill;
            mGrid.AllowUserToAddRows = false;
            mGrid.AllowUserToDeleteRows = false;
            mGrid.AllowUserToResizeRows = false;
            mGrid.ReadOnly = true;
            mGrid.MultiSelect = false;
            mGrid.RowHeadersVisible = false;
            mGrid.SelectionMode = DataGridViewSelectionMode.FullRowSelect;
            mGrid.AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill;
            mGrid.ColumnHeadersHeightSizeMode = DataGridViewColumnHeadersHeightSizeMode.AutoSize;
            mGrid.BackgroundColor = Color.White;
            mGrid.BorderStyle = BorderStyle.None;
            mGrid.GridColor = GRID_LINE_COLOR;
            mGrid.CellBorderStyle = DataGridViewCellBorderStyle.SingleHorizontal;
            mGrid.DefaultCellStyle.Padding = new Padding(4, 3, 4, 3);
            mGrid.DefaultCellStyle.ForeColor = INK;
            mGrid.DefaultCellStyle.SelectionBackColor = SELECTION_COLOR;
            mGrid.DefaultCellStyle.SelectionForeColor = INK;
            mGrid.EnableHeadersVisualStyles = false;
            mGrid.ColumnHeadersBorderStyle = DataGridViewHeaderBorderStyle.None;
            mGrid.ColumnHeadersDefaultCellStyle.BackColor = COLUMN_HEADER_COLOR;
            mGrid.ColumnHeadersDefaultCellStyle.SelectionBackColor = COLUMN_HEADER_COLOR;
            mGrid.ColumnHeadersDefaultCellStyle.ForeColor = HEADER_COLOR;
            mGrid.ColumnHeadersDefaultCellStyle.Padding = new Padding(4, 5, 4, 5);
            foreach (string header in new[] { "Room", "Temperature", "Measured", "Set to", "Schedule", "Heater", "Control", "Relay", "Room id" })
            {
                int column = mGrid.Columns.Add(header, header);
                mGrid.Columns[column].SortMode = DataGridViewColumnSortMode.NotSortable;
            }
            mGrid.Columns["Relay"].FillWeight = 60;
            mGrid.Columns["Room id"].FillWeight = 130;

            mOutput.Items.Add(NO_OUTPUT);
            for (int i = 0; i < OUTPUT_COUNT; i++) mOutput.Items.Add(i.ToString(CultureInfo.InvariantCulture));
            mPeriod.Items.AddRange(new object[]
            {
                new Period { Text = "1 hour", Minutes = 60 },
                new Period { Text = "6 hours", Minutes = 6 * 60 },
                new Period { Text = "24 hours", Minutes = 24 * 60 },
                new Period { Text = "7 days", Minutes = 7 * 24 * 60 },
                new Period { Text = "31 days", Minutes = 31 * 24 * 60 }
            });
            mPeriod.SelectedIndex = 2;

            mEditPanel.Dock = DockStyle.Fill;
            mEditPanel.AutoSize = true;
            mEditPanel.Margin = new Padding(0);
            mEditPanel.BackColor = PANEL_COLOR;
            StyleButton(mSaveRoom);
            StyleButton(mSaveTemperature);
            StyleButton(mEditSchedule);
            StyleButton(mCheckSensor);
            mEditPanel.Padding = new Padding(4, 6, 4, 6);
            mEditPanel.Controls.AddRange(new Control[]
            {
                CreateLabel("Name"), mName, CreateLabel("Relay"), mOutput, mSaveRoom,
                CreateLabel("     Set temperature (°C)"), mSetTemperature, mSaveTemperature,
                CreateLabel("     History"), mPeriod
            });

            var layout = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 5, BackColor = Color.White };
            layout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 40));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 60));
            mGrid.Margin = new Padding(0);
            layout.Controls.Add(CreateHeader(), 0, 0);
            layout.Controls.Add(mGrid, 0, 1);
            layout.Controls.Add(mEditPanel, 0, 2);
            layout.Controls.Add(CreateInfoPanel(), 0, 3);
            layout.Controls.Add(mChart, 0, 4);

            var status = new StatusStrip { BackColor = PANEL_COLOR };
            status.Items.Add(mMessageLabel);

            Controls.Add(layout);
            Controls.Add(status);
            ResumeLayout(true);
        }

        private Control CreateHeader()
        {
            var header = new TableLayoutPanel
            {
                Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 3, RowCount = 1,
                BackColor = HEADER_COLOR, Margin = new Padding(0), Padding = new Padding(8, 6, 8, 9)
            };
            header.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            header.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            header.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            header.Controls.Add(new PictureBox
            {
                Image = Icon.ToBitmap(), SizeMode = PictureBoxSizeMode.Zoom, Size = new Size(36, 36)
            }, 0, 0);
            header.Controls.Add(new Label
            {
                Text = Text, AutoSize = true, Anchor = AnchorStyles.Left,
                Font = new Font("Segoe UI Semibold", 15f), ForeColor = Color.White
            }, 1, 0);
            header.Controls.Add(mConnectionLabel, 2, 0);
            header.Paint += (sender, e) =>
            {
                using (var brush = new SolidBrush(HEADER_LINE_COLOR))
                {
                    e.Graphics.FillRectangle(brush, 0, header.Height - 3, header.Width, 3);
                }
            };
            return header;
        }

        private static Label CreateInfoLabel()
        {
            return new Label { Dock = DockStyle.Fill, AutoEllipsis = true, TextAlign = ContentAlignment.MiddleLeft };
        }

        private Control CreateInfoPanel()
        {
            var panel = new TableLayoutPanel
            {
                Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 3, RowCount = 2,
                BackColor = PANEL_COLOR, Margin = new Padding(0), Padding = new Padding(4, 0, 4, 6)
            };
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
            panel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            mEditSchedule.Dock = DockStyle.Fill;   // both buttons equally wide
            panel.Controls.Add(mEditSchedule, 0, 0);
            panel.Controls.Add(mScheduleEnabled, 1, 0);
            panel.Controls.Add(mScheduleLabel, 2, 0);
            panel.Controls.Add(mCheckSensor, 0, 1);
            panel.Controls.Add(mSensorLabel, 1, 1);
            panel.SetColumnSpan(mSensorLabel, 2);
            return panel;
        }

        private static void StyleButton(Button button)
        {
            button.FlatStyle = FlatStyle.Flat;
            button.FlatAppearance.BorderSize = 0;
            button.ForeColor = Color.White;
            button.BackColor = ACCENT_COLOR;
            button.EnabledChanged += (sender, e) => button.BackColor = button.Enabled ? ACCENT_COLOR : COLUMN_HEADER_COLOR;
        }

        private static Label CreateLabel(string text)
        {
            return new Label { Text = text, AutoSize = true, Margin = new Padding(3, 8, 0, 3) };
        }

        private Room SelectedRoom
        {
            get { return mGrid.SelectedRows.Count > 0 ? mGrid.SelectedRows[0].Tag as Room : null; }
        }

        private int SelectedMinutes
        {
            get { return ((Period)mPeriod.SelectedItem).Minutes; }
        }

        #region events from the server
        private void OnConnectionChanged(string error)
        {
            mConnected = error == null;
            mHistoryRequested = DateTime.MinValue;   // refresh the chart immediately after a reconnect
            mMessageLabel.Text = "";
            ShowConnection(mConnected ? "connected" : "not connected (" + error + "), trying again");
            RefreshRows();
        }

        private void OnRoomsReceived(List<Room> rooms)
        {
            Room selected = SelectedRoom;
            string selectedId = selected == null ? null : selected.RoomId;
            mRooms = rooms.OrderBy(room => room.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToList();

            mUpdatingGrid = true;
            while (mGrid.Rows.Count > mRooms.Count) mGrid.Rows.RemoveAt(mGrid.Rows.Count - 1);
            while (mGrid.Rows.Count < mRooms.Count) mGrid.Rows.Add();
            for (int i = 0; i < mRooms.Count; i++) mGrid.Rows[i].Tag = mRooms[i];
            int index = Math.Max(0, mRooms.FindIndex(room => room.RoomId == selectedId));
            if (mRooms.Count > 0 && !mGrid.Rows[index].Selected) mGrid.CurrentCell = mGrid.Rows[index].Cells[0];
            mUpdatingGrid = false;

            RefreshRows();
            SelectRoom();
        }

        private void OnHistoryReceived(int requestId, List<HistoryPoint> points)
        {
            // Skip the answer when another room or period was selected in the meantime
            if (requestId != mHistoryRequestId || mEditedRoom == null) return;
            mChart.Show(mEditedRoom.DisplayName, SelectedMinutes, points);
        }
        #endregion

        private void OnTimer()
        {
            RefreshRows();
            RequestHistory(false);
        }

        private void ShowConnection(string text)
        {
            mConnectionLabel.Text = "● " + mServer + ": " + text;
            mConnectionLabel.ForeColor = mConnected ? CONNECTED_COLOR : DISCONNECTED_COLOR;
            UpdateButtons();
        }

        private void UpdateButtons()
        {
            mEditPanel.Enabled = mConnected && mEditedRoom != null;
            mEditSchedule.Enabled = mEditPanel.Enabled && mEditedRoom.Schedule != null;
            mScheduleEnabled.Enabled = mEditPanel.Enabled && mEditedRoom.ScheduleEnabled != null;
        }

        private void RefreshRows()
        {
            foreach (DataGridViewRow row in mGrid.Rows)
            {
                var room = (Room)row.Tag;
                bool stale = room.IsStale;
                SetCell(row, 0, room.DisplayName);
                SetCell(row, 1, FormatTemperature(room.Temperature, "0.00"));
                SetCell(row, 2, FormatAge(room.AgeSeconds));
                SetCell(row, 3, FormatTemperature(room.SetTemperature, "0.0"));
                SetCell(row, 4, FormatScheduleState(room));
                SetCell(row, 5, !mConnected ? "Unknown" : room.HeaterOn ? "On" : "Off");
                SetCell(row, 6, FormatControl(room));
                SetCell(row, 7, room.HeaterOutput.HasValue ? room.HeaterOutput.ToString() : NO_OUTPUT);
                SetCell(row, 8, room.RoomId);
                // The same colors for a selected row, otherwise the selection hides the state
                SetColors(row.Cells[2].Style, stale ? STALE_COLOR : Color.Empty, Color.Empty);
                SetColors(row.Cells[5].Style, Color.Empty, mConnected && room.HeaterOn ? HEATER_COLOR : Color.Empty);
                SetColors(row.DefaultCellStyle, mConnected ? Color.Empty : SystemColors.GrayText, Color.Empty);
            }
        }

        private static void SetColors(DataGridViewCellStyle style, Color text, Color background)
        {
            style.ForeColor = text;
            style.SelectionForeColor = text;
            style.BackColor = background;
            style.SelectionBackColor = background;
        }

        private static void SetCell(DataGridViewRow row, int column, string text)
        {
            if (!Equals(row.Cells[column].Value, text)) row.Cells[column].Value = text;
        }

        private static string FormatTemperature(double? temperature, string format)
        {
            return temperature.HasValue ? temperature.Value.ToString(format) + " °C" : "-";
        }

        private static string FormatControl(Room room)
        {
            if (room.Learning == true) return "PID learning";
            return room.Learning == false && room.HeaterOutput.HasValue ? "PID active" : "";
        }

        private static string FormatScheduleState(Room room)
        {
            if (room.Schedule == null) return "";
            return room.ScheduleEnabled == false ? "Off" : room.Schedule.Count == 0 ? "None" : "On";
        }

        private static string FormatSchedule(Room room)
        {
            if (room == null) return "";
            if (room.Schedule == null) return "Not supported by this version of the server";
            string text = room.Schedule.Count == 0 ? "No schedule" : string.Join("   •   ", room.Schedule.Select(
                entry => (entry.DaysText + "  " + entry.TimeText).Trim() + "  " + entry.Temperature.ToString("0.0") + " °C"));
            // Switched off is not the same as no heating
            return room.ScheduleEnabled != false ? text
                 : "Off, the heater still keeps " + FormatTemperature(room.SetTemperature, "0.0") + "   (" + text + ")";
        }

        private static string FormatAge(double? seconds)
        {
            if (!seconds.HasValue) return "Never";
            if (seconds < Room.STALE_SECONDS) return (int)seconds + " s ago";
            string age = seconds < 7200 ? (int)(seconds / 60) + " min" : seconds < 172800 ? (int)(seconds / 3600) + " hours"
                                                                                         : (int)(seconds / 86400) + " days";
            return "No data for " + age;
        }

        private void SelectRoom()
        {
            Room room = SelectedRoom;
            bool sameRoom = room != null && mEditedRoom != null && room.RoomId == mEditedRoom.RoomId;

            // Keep what the user is typing: only replace fields that still have the previous value
            if (!sameRoom || mName.Text == NameText(mEditedRoom)) mName.Text = NameText(room);
            if (!sameRoom || mOutput.SelectedIndex == OutputIndex(mEditedRoom)) mOutput.SelectedIndex = OutputIndex(room);
            if (!sameRoom || mSetTemperature.Value == SetTemperatureValue(mEditedRoom)) mSetTemperature.Value = SetTemperatureValue(room);

            mEditedRoom = room;
            UpdateButtons();
            mScheduleLabel.Text = FormatSchedule(room);
            mScheduleEnabled.Checked = room != null && room.Schedule != null && room.ScheduleEnabled != false;
            if (!sameRoom)
            {
                mSensorLabel.Text = "";
                mCheckSensor.Enabled = room != null;
            }
            if (room == null) mChart.Clear("");
            else RequestHistory(!sameRoom);
        }

        private static string NameText(Room room)
        {
            return room == null ? "" : room.Name ?? "";
        }

        private int OutputIndex(Room room)
        {
            if (room == null || !room.HeaterOutput.HasValue) return 0;
            int index = room.HeaterOutput.Value + 1;
            return index >= 1 && index <= OUTPUT_COUNT ? index : -1;
        }

        private decimal SetTemperatureValue(Room room)
        {
            if (room == null || !room.SetTemperature.HasValue) return mSetTemperature.Minimum;
            decimal value = Math.Round((decimal)room.SetTemperature.Value, 1);
            return Math.Min(mSetTemperature.Maximum, Math.Max(mSetTemperature.Minimum, value));
        }

        private void SaveRoom()
        {
            if (mEditedRoom == null) return;

            // Only send what the user changed
            var changes = new Dictionary<string, object>();
            string name = mName.Text.Trim();
            if (name != NameText(mEditedRoom)) changes["name"] = name.Length == 0 ? null : name;
            int index = mOutput.SelectedIndex;
            if (index >= 0 && index != OutputIndex(mEditedRoom)) changes["heaterOutput"] = index == 0 ? (object)null : index - 1;
            mName.Text = name;
            if (changes.Count == 0) return;

            ShowSendResult(mClient.SendSetRoom(mEditedRoom.RoomId, changes));
        }

        private void SaveTemperature()
        {
            if (mEditedRoom == null) return;
            ShowSendResult(mClient.SendSetTemperature(mEditedRoom.RoomId, mSetTemperature.Value));
        }

        // The check box follows the answer of the server
        private void SwitchSchedule()
        {
            if (mEditedRoom == null || mEditedRoom.ScheduleEnabled == null) return;
            ShowSendResult(mClient.SendSetScheduleEnabled(mEditedRoom.RoomId, !mEditedRoom.ScheduleEnabled.Value));
        }

        private void EditSchedule()
        {
            if (mEditedRoom == null || mEditedRoom.Schedule == null) return;
            string roomId = mEditedRoom.RoomId;   // another room can be selected when this one disappears
            bool withDays = mEditedRoom.ScheduleEnabled != null;
            Func<List<ScheduleEntry>, bool> save = schedule =>
            {
                mMessageLabel.Text = "";   // before sending, otherwise it can hide the answer
                return mClient.SendSetSchedule(roomId, schedule, withDays);
            };
            using (var form = new ScheduleForm(mEditedRoom.DisplayName, mEditedRoom.Schedule, withDays, save))
            {
                form.ShowDialog(this);
            }
        }

        // Asks the sensor directly, so this also works without the server
        private async void CheckSensor()
        {
            if (mEditedRoom == null) return;
            string roomId = mEditedRoom.RoomId;
            string host = SensorStatus.GetHost(mEditedRoom, mServerHost);
            mCheckSensor.Enabled = false;
            mSensorLabel.Text = "Asking " + host + "...";

            string status = await Task.Run(() => SensorStatus.Read(host));

            // Skip the answer when another room was selected in the meantime
            if (IsDisposed || mEditedRoom == null || mEditedRoom.RoomId != roomId) return;
            mSensorLabel.Text = status;
            mCheckSensor.Enabled = true;
        }

        private void ShowSendResult(bool sent)
        {
            mMessageLabel.Text = sent ? "" : "Not sent, there is no connection";
        }

        private void RequestHistory(bool changed)
        {
            if (mEditedRoom == null) return;
            if (changed) mChart.Clear(mEditedRoom.DisplayName + ": loading...");
            if (!mConnected) return;
            if (!changed && DateTime.UtcNow - mHistoryRequested < TimeSpan.FromSeconds(HISTORY_REFRESH_SECONDS)) return;

            mHistoryRequested = DateTime.UtcNow;
            mHistoryRequestId = mClient.RequestHistory(mEditedRoom.RoomId, SelectedMinutes);
        }
    }
}
