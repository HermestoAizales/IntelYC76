/*
 * Yc76Cfg.cs - Konfigurations-Tool fuer den Intel YC76 Webcam Source Filter.
 *
 * MPC-BE / VLC zeigen keine UI fuer die ProcAmp-Werte eines Source Filters,
 * deshalb liegen alle Einstellungen in HKCU\Software\YC76Webcam und werden
 * vom Filter bei jedem Start angewendet (OTC 4b). Dieses Tool pflegt die
 * Werte und schreibt sie optional live in die Kamera (nur wenn kein Player
 * die Kamera haelt), ueber die gspca-Sequenz stream-off -> write -> on.
 *
 * Build: cfg\build_cfg.bat  (csc.exe von .NET Framework 4, kein SDK noetig)
 * Laufzeit: libusb-1.0.dll muss neben der EXE liegen (wie die DShow-DLL).
 */
using System;
using System.Drawing;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;
using System.Runtime.InteropServices;

namespace Yc76Cfg
{
    internal static class Program
    {
        [STAThread]
        private static void Main()
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new ConfigForm());
        }
    }

    /* ---- libusb P/Invoke (nur fuer live lesen/schreiben) ---- */
    internal static class LibUsb
    {
        [DllImport("libusb-1.0.dll")]
        internal static extern int libusb_init(ref IntPtr context);
        [DllImport("libusb-1.0.dll")]
        internal static extern IntPtr libusb_open_device_with_vid_pid(IntPtr context, ushort vid, ushort pid);
        [DllImport("libusb-1.0.dll")]
        internal static extern int libusb_control_transfer(IntPtr dev, byte bmRequestType, byte bRequest,
            ushort wValue, ushort wIndex, byte[] data, ushort length, int timeout);
        [DllImport("libusb-1.0.dll")]
        internal static extern void libusb_close(IntPtr dev);
        [DllImport("libusb-1.0.dll")]
        internal static extern void libusb_exit(IntPtr context);

        internal const ushort VID = 0x04C8, PID = 0x0720;

        internal static int RegWrite(IntPtr dev, uint value, byte reg)
        {
            return libusb_control_transfer(dev, 0x40, 0x02, (ushort)value, (ushort)reg,
                                           new byte[0], 0, 1000);
        }

        internal static int RegRead(IntPtr dev, byte reg, out int value)
        {
            byte[] buf = new byte[2];
            int ret = libusb_control_transfer(dev, 0xC0, 0x03, 0, (ushort)reg, buf, 2, 1000);
            value = (ret >= 1) ? buf[0] : -1;
            return ret;
        }
    }

    internal sealed class ConfigForm : Form
    {
        private const string RegPath = @"Software\YC76Webcam";

        /* Compile-time defaults, gespiegelt zu include/yc76.h */
        private static readonly int[] DefCtrl = { 4, 4, 2, 4, 25 };   /* bri, con, sat, sharp, wb */
        private static readonly int[] MaxCtrl = { 9, 9, 9, 9, 33 };
        private static readonly string[] CtlName =
            { "Helligkeit", "Kontrast", "Sättigung", "Schärfe", "Weißabgleich" };
        private static readonly string[] CtlKey =
            { "Brightness", "Contrast", "Saturation", "Sharpness", "WhiteBalance" };
        /* Register zuordnung in der Reihenfolge von CtlName/CtlKey */
        private static readonly byte[] CtrlRegs = { 0x02, 0x04, 0x05, 0x03, 0x01 };

        private readonly ComboBox m_cmbRes = new ComboBox();
        private readonly ComboBox m_cmbFmt = new ComboBox();
        private readonly TrackBar[] m_trk = new TrackBar[5];
        private readonly Label[] m_lbl = new Label[5];
        private readonly Label m_status = new Label();
        private readonly Button m_btnRead = new Button();
        private readonly Button m_btnApply = new Button();
        private readonly Button m_btnSave = new Button();
        private readonly Button m_btnDef = new Button();

        internal ConfigForm()
        {
            Text = "YC76 Webcam - Konfiguration";
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = new Size(430, 470);

            var grpImg = new GroupBox { Text = "Bild (gilt ab naechstem Player-Start)", Location = new Point(10, 8), Size = new Size(410, 70) };
            m_cmbRes.DropDownStyle = ComboBoxStyle.DropDownList;
            m_cmbRes.Items.AddRange(new object[] { "160 x 136  (~11 fps)", "176 x 144  (~10 fps)", "320 x 240  (~3 fps)" });
            var lblRes = new Label { Text = "Aufloesung:", Location = new Point(15, 28), AutoSize = true };
            var lblFmt = new Label { Text = "Format:", Location = new Point(300, 28), AutoSize = true };
            m_cmbFmt.Items.AddRange(new object[] { "YUY2", "YV12" });
            m_cmbFmt.DropDownStyle = ComboBoxStyle.DropDownList;
            m_cmbFmt.Location = new Point(350, 25); m_cmbFmt.Size = new Size(50, 25);
            grpImg.Controls.Add(lblRes); grpImg.Controls.Add(m_cmbRes);
            grpImg.Controls.Add(lblFmt); grpImg.Controls.Add(m_cmbFmt);
            grpImg.Height = 60;
            m_cmbRes.Location = new Point(90, 22); m_cmbRes.Size = new Size(160, 25);
            Controls.Add(grpImg);

            var grpCtl = new GroupBox { Text = "Steuerung (IAMVideoProcAmp-Werte)", Location = new Point(10, 74), Size = new Size(410, 250) };
            for (int i = 0; i < 5; i++) {
                var y = 25 + i * 42;
                var lbl = new Label { Text = CtlName[i], Location = new Point(12, y + 3), Size = new Size(110, 20) };
                var trk = new TrackBar { Minimum = 0, Maximum = MaxCtrl[i], Location = new Point(125, y), Size = new Size(200, 30), TickStyle = TickStyle.None };
                var val = new Label { Text = "0", Location = new Point(335, y + 3), Size = new Size(40, 20) };
                int idx = i;
                trk.ValueChanged += delegate { m_lbl[idx].Text = m_trk[idx].Value.ToString(); };
                m_trk[i] = trk; m_lbl[i] = val;
                grpCtl.Controls.Add(lbl); grpCtl.Controls.Add(trk); grpCtl.Controls.Add(val);
            }
            Controls.Add(grpCtl);

            m_btnRead.Text = "Von Kamera lesen"; m_btnRead.Location = new Point(10, 332); m_btnRead.Size = new Size(140, 30);
            m_btnApply.Text = "Anwenden + speichern"; m_btnApply.Location = new Point(160, 332); m_btnApply.Size = new Size(160, 30);
            m_btnSave.Text = "Nur speichern"; m_btnSave.Location = new Point(330, 332); m_btnSave.Size = new Size(90, 30);
            m_btnDef.Text = "Defaults"; m_btnDef.Location = new Point(10, 368); m_btnDef.Size = new Size(100, 28);
            m_btnRead.Click += delegate { BtnRead(); };
            m_btnApply.Click += delegate { BtnApply(); };
            m_btnSave.Click += delegate { SaveRegistry(true); };
            m_btnDef.Click += delegate { LoadValues(null, true); };
            Controls.Add(m_btnRead); Controls.Add(m_btnApply);
            Controls.Add(m_btnSave); Controls.Add(m_btnDef);

            m_status.Location = new Point(10, 404); m_status.Size = new Size(410, 60);
            m_status.ForeColor = Color.DarkSlateGray;
            Controls.Add(m_status);

            LoadValues(null, false);
            Status("Bereit. Werte gelten ab dem naechsten Player-Start; \"Anwenden\" schreibt zusaetzlich live in die Kamera (Player vorher schließen).");
        }

        private void LoadValues(int[] camVals, bool defaults)
        {
            int res = ReadRegDword("Resolution", 0);
            int fmt = ReadRegDword("Format", 0);
            m_cmbRes.SelectedIndex = Math.Max(0, Math.Min(2, res));
            m_cmbFmt.SelectedIndex = Math.Max(0, Math.Min(1, fmt));
            for (int i = 0; i < 5; i++) {
                int v = defaults ? DefCtrl[i]
                                 : ReadRegDword(CtlKey[i], DefCtrl[i]);
                if (camVals != null) v = camVals[i];
                v = Math.Max(0, Math.Min(MaxCtrl[i], v));
                m_trk[i].Value = v;
                m_lbl[i].Text = v.ToString();
            }
        }

        private static int ReadRegDword(string name, int def)
        {
            using (RegistryKey k = Registry.CurrentUser.OpenSubKey(RegPath)) {
                if (k == null) return def;
                object o = k.GetValue(name);
                if (o is int) {
                    int v = (int)o;
                    return v;
                }
                return def;
            }
        }

        private void SaveRegistry(bool fromUi)
        {
            using (RegistryKey k = Registry.CurrentUser.CreateSubKey(RegPath)) {
                k.SetValue("Resolution", m_cmbRes.SelectedIndex, RegistryValueKind.DWord);
                k.SetValue("Format", m_cmbFmt.SelectedIndex, RegistryValueKind.DWord);
                for (int i = 0; i < 5; i++)
                    k.SetValue(CtlKey[i], m_trk[i].Value, RegistryValueKind.DWord);
            }
            if (fromUi)
                Status("Gespeichert in HKCU\\Software\\YC76Webcam. Der Filter wendet die Werte beim naechsten Player-Start an.");
        }

        private void BtnRead()
        {
            int[] vals = new int[5];
            IntPtr ctx = IntPtr.Zero;
            try {
                if (LibUsb.libusb_init(ref ctx) != 0) { Status("libusb init fehlgeschlagen."); return; }
                IntPtr dev = LibUsb.libusb_open_device_with_vid_pid(ctx, LibUsb.VID, LibUsb.PID);
                if (dev == IntPtr.Zero) { Status("Kamera nicht geoeffnet (nicht angeschlossen oder von einem Player belegt)."); return; }
                try {
                    for (int i = 0; i < 5; i++) {
                        int v;
                        LibUsb.RegRead(dev, CtrlRegs[i], out v);
                        vals[i] = v;
                    }
                } finally { LibUsb.libusb_close(dev); }
                LoadValues(vals, false);
                Status("Kamerawerte gelesen und uebernommen (noch nicht gespeichert).");
            } finally {
                if (ctx != IntPtr.Zero) LibUsb.libusb_exit(ctx);
            }
        }

        private void BtnApply()
        {
            SaveRegistry(false);
            IntPtr ctx = IntPtr.Zero;
            try {
                if (LibUsb.libusb_init(ref ctx) != 0)
                { Status("Nur gespeichert (libusb init fehlgeschlagen)."); return; }
                IntPtr dev = LibUsb.libusb_open_device_with_vid_pid(ctx, LibUsb.VID, LibUsb.PID);
                if (dev == IntPtr.Zero)
                { Status("Gespeichert, aber Kamera belegt/nicht gefunden - live nicht uebertragen. Gilt ab naechstem Player-Start."); return; }
                try {
                    /* boot readiness (chip bootet ~6.5 s nach Power-on) */
                    for (int i = 0; i < 15; i++) {
                        int st;
                        LibUsb.RegRead(dev, 0x10, out st);
                        if (st == 3) break;
                        Thread.Sleep(200);
                    }
                    LibUsb.RegWrite(dev, 0, 0x0B);            /* stream off */
                    for (int i = 0; i < 5; i++)
                        LibUsb.RegWrite(dev, (uint)m_trk[i].Value, CtrlRegs[i]);
                    LibUsb.RegWrite(dev, 1, 0x0B);            /* stream on */
                } finally { LibUsb.libusb_close(dev); }
                Status("Live in die Kamera geschrieben und in der Registry gespeichert.");
            } finally {
                if (ctx != IntPtr.Zero) LibUsb.libusb_exit(ctx);
            }
        }

        private void Status(string text)
        {
            m_status.Text = text;
        }
    }
}