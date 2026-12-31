using System;
using System.Configuration;
using System.Windows.Forms;

namespace HeatingAdmin
{
    static class Program
    {
        /// <summary>
        /// Usage: HeatingAdmin.exe [host [port]]. The defaults come from HeatingAdmin.exe.config.
        /// </summary>
        [STAThread]
        static void Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            string host = args.Length > 0 ? args[0] : ConfigurationManager.AppSettings["ServerHost"];
            string portText = args.Length > 1 ? args[1] : ConfigurationManager.AppSettings["ServerPort"];
            int port;
            if (string.IsNullOrWhiteSpace(host) || !int.TryParse(portText, out port) || port < 1 || port > 65535)
            {
                MessageBox.Show("Invalid server address. Check ServerHost and ServerPort in HeatingAdmin.exe.config.",
                    "Heating admin", MessageBoxButtons.OK, MessageBoxIcon.Error);
                return;
            }

            Application.Run(new MainForm(host, port));
        }
    }
}
