using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Sophie2DualSenseStudio;

public sealed class EventLogItem
{
    public ulong Seq { get; set; }
    public string TimeStr { get; set; } = "";
    public string Source { get; set; } = "";
    public int SeId { get; set; } = -1;
    public string Name { get; set; } = "";
    public string Category { get; set; } = "";
    public int Preset { get; set; }
    public string PresetName { get; set; } = "";
    public float Gain { get; set; }
    public bool Suppressed { get; set; }
    public string GainText => Suppressed ? "已屏蔽" : $"{Gain * 100f:0}%";
}

public sealed class StudioTelemetry
{
    public bool GameConnected { get; set; }
    public bool HooksActive { get; set; }
    public bool DgArmed { get; set; }
    public int Conn { get; set; }          // 0=Disconnected, 1=USB, 2=Bluetooth
    public bool HidRelayed { get; set; }   // True when Studio relays HID (Steam Input cloaking bypass)
    public bool IsEdge { get; set; }
    public bool HdAudio { get; set; }
    public string Endpoint { get; set; } = "";
    public string ModeName { get; set; } = "Unknown";
    public string WeatherName { get; set; } = "Sunny";
    public float EnvL { get; set; }
    public float EnvR { get; set; }
    public float EnvLow { get; set; }
    public float EnvHigh { get; set; }
    public byte LightR { get; set; }
    public byte LightG { get; set; }
    public byte LightB { get; set; }
    public float TrigScale { get; set; } = 0.8f;
    public bool SpkEnabled { get; set; } = true;
    public float SpkVolume { get; set; } = 0.65f;
    public int[] LTrig { get; set; } = new int[5];
    public int[] RTrig { get; set; } = new int[5];
    public ulong TotalEvents { get; set; }
    public List<EventLogItem> NewEvents { get; } = new();
    public JsonObject? ConfigJson { get; set; }
}

public sealed class CoreBridge : IDisposable
{
    private const string PipeName = "Sophie2DualSense";
    private readonly string _configPath;
    private NamedPipeClientStream? _pipe;
    private StreamReader? _reader;
    private StreamWriter? _writer;
    private bool _offlineStarted;
    private bool _hidRelayStarted;
    private ulong _lastSeq;
    private long _lastPipeAttemptTick;
    private readonly object _lock = new();

    [StructLayout(LayoutKind.Sequential)]
    private struct CTelemetry
    {
        public int conn, isEdge, hdAudio, mode, weather;
        public float envL, envR;
        public int lightR, lightG, lightB;
        public int leftTrigMode, rightTrigMode;
    }

    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    private static extern int s2ds_start(string configPath);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_stop();
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_apply_config_json([MarshalAs(UnmanagedType.LPUTF8Str)] string json, int save);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern int s2ds_get_config_json(byte[] buf, int bufLen);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_test_preset(int preset, float gain, float pan);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_test_trigger(int lm, int l0, int l1, int l2, int l3, int rm, int r0, int r1, int r2, int r3, float dur);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_test_lightbar(int r, int g, int b, float dur);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_simulate_se(int seId);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_simulate_mode(int mode);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_get_telemetry(out CTelemetry t);

    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_hid_relay_start();
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_hid_relay_stop();
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern void s2ds_hid_relay_update(int hdAudio, float trigScale,
        int lm, int l0, int l1, int l2, int l3,
        int rm, int r0, int r1, int r2, int r3,
        int r, int g, int b, float envLow, float envHigh,
        int spkEn, float spkVol);
    [DllImport("Sophie2DualSenseCore.dll", CallingConvention = CallingConvention.Cdecl)]
    private static extern int s2ds_hid_relay_get_conn(out int isEdge);

    private static readonly string[] ModeNames = { "Unknown", "Title", "Field", "Battle", "AlchemyMix", "Fishing", "Slingshot", "Sickle", "Hammer", "WeatherOp", "Menu", "Cutscene", "PhotoMode" };
    private static readonly string[] WeatherNames = { "Sunny", "Cloudy", "Rain", "Thunder", "Snow" };

    public bool IsGameConnected => _pipe != null && _pipe.IsConnected;

    public CoreBridge(string configPath)
    {
        _configPath = configPath;
    }

    private void EnsureOfflineStarted()
    {
        StopHidRelayIfRunning();
        if (_offlineStarted) return;
        try { s2ds_start(_configPath); _offlineStarted = true; } catch { }
    }

    private void StopOfflineIfRunning()
    {
        if (!_offlineStarted) return;
        try { s2ds_stop(); } catch { }
        _offlineStarted = false;
    }

    private void EnsureHidRelayStarted()
    {
        if (_hidRelayStarted) return;
        try { s2ds_hid_relay_start(); _hidRelayStarted = true; } catch { }
    }

    private void StopHidRelayIfRunning()
    {
        if (!_hidRelayStarted) return;
        try { s2ds_hid_relay_stop(); } catch { }
        _hidRelayStarted = false;
    }

    private void DisconnectPipe()
    {
        try { _writer?.Dispose(); } catch { }
        try { _reader?.Dispose(); } catch { }
        try { _pipe?.Dispose(); } catch { }
        _writer = null;
        _reader = null;
        _pipe = null;
    }

    private bool TryConnectPipe()
    {
        if (_pipe != null && _pipe.IsConnected) return true;
        DisconnectPipe();
        long now = Environment.TickCount64;
        if (now - _lastPipeAttemptTick < 750) return false;
        _lastPipeAttemptTick = now;
        try
        {
            var p = new NamedPipeClientStream(".", PipeName, PipeDirection.InOut);
            p.Connect(10);
            StopOfflineIfRunning();
            _pipe = p;
            _reader = new StreamReader(p, Encoding.UTF8, false, 4096, true);
            _writer = new StreamWriter(p, new UTF8Encoding(false), 4096, true) { AutoFlush = true };
            _lastSeq = 0;
            return true;
        }
        catch { return false; }
    }

    private string? SendPipeCommand(string jsonLine)
    {
        if (_pipe == null || !_pipe.IsConnected || _writer == null || _reader == null) return null;
        try
        {
            _writer.WriteLine(jsonLine);
            return _reader.ReadLine();
        }
        catch
        {
            DisconnectPipe();
            return null;
        }
    }

    public StudioTelemetry Poll(bool requestConfig = false)
    {
        lock (_lock)
        {
            if (TryConnectPipe())
            {
                string cmd = requestConfig
                    ? $"{{\"cmd\":\"get_status\",\"afterSeq\":{_lastSeq}}}"
                    : $"{{\"cmd\":\"poll\",\"afterSeq\":{_lastSeq}}}";
                string? resp = SendPipeCommand(cmd);
                if (!string.IsNullOrEmpty(resp))
                {
                    var st = ParsePipePoll(resp);
                    // Steam Input HID cloak auto-bridge:
                    // If the game process couldn't see HID directly (conn == 0), relay Adaptive Triggers & Lightbar from Studio!
                    if (st.Conn == 0)
                    {
                        EnsureHidRelayStarted();
                        if (_hidRelayStarted)
                        {
                            try
                            {
                                s2ds_hid_relay_update(
                                    st.HdAudio ? 1 : 0, st.TrigScale,
                                    st.LTrig[0], st.LTrig[1], st.LTrig[2], st.LTrig[3], st.LTrig[4],
                                    st.RTrig[0], st.RTrig[1], st.RTrig[2], st.RTrig[3], st.RTrig[4],
                                    st.LightR, st.LightG, st.LightB, st.EnvLow, st.EnvHigh,
                                    st.SpkEnabled ? 1 : 0, st.SpkVolume);
                                int relayConn = s2ds_hid_relay_get_conn(out int edge);
                                if (relayConn != 0)
                                {
                                    st.Conn = relayConn;
                                    st.IsEdge = edge != 0;
                                    st.HidRelayed = true;
                                }
                            }
                            catch { }
                        }
                    }
                    else
                    {
                        StopHidRelayIfRunning();
                    }
                    return st;
                }
            }

            // Fallback to Offline Preview Mode
            EnsureOfflineStarted();
            var off = new StudioTelemetry { GameConnected = false, HooksActive = false };
            if (_offlineStarted)
            {
                try
                {
                    s2ds_get_telemetry(out var ct);
                    off.Conn = ct.conn;
                    off.IsEdge = ct.isEdge != 0;
                    off.HdAudio = ct.hdAudio != 0;
                    off.ModeName = (ct.mode >= 0 && ct.mode < ModeNames.Length) ? ModeNames[ct.mode] : "Unknown";
                    off.WeatherName = (ct.weather >= 0 && ct.weather < WeatherNames.Length) ? WeatherNames[ct.weather] : "Sunny";
                    off.EnvL = ct.envL;
                    off.EnvR = ct.envR;
                    off.LightR = (byte)Math.Clamp(ct.lightR, 0, 255);
                    off.LightG = (byte)Math.Clamp(ct.lightG, 0, 255);
                    off.LightB = (byte)Math.Clamp(ct.lightB, 0, 255);
                    if (requestConfig)
                    {
                        byte[] buf = new byte[32768];
                        int n = s2ds_get_config_json(buf, buf.Length);
                        if (n > 0)
                            off.ConfigJson = JsonNode.Parse(Encoding.UTF8.GetString(buf, 0, n)) as JsonObject;
                    }
                }
                catch { }
            }
            return off;
        }
    }

    private StudioTelemetry ParsePipePoll(string json)
    {
        var st = new StudioTelemetry { GameConnected = true };
        try
        {
            var root = JsonNode.Parse(json) as JsonObject;
            if (root == null) return st;
            st.Conn = root["conn"]?.GetValue<int>() ?? 0;
            st.IsEdge = root["isEdge"]?.GetValue<bool>() ?? false;
            st.HdAudio = root["hdAudio"]?.GetValue<bool>() ?? false;
            st.Endpoint = root["endpoint"]?.GetValue<string>() ?? "";
            st.HooksActive = root["hooksActive"]?.GetValue<bool>() ?? false;
            st.DgArmed = root["dgArmed"]?.GetValue<bool>() ?? false;
            st.ModeName = root["modeName"]?.GetValue<string>() ?? "Unknown";
            st.WeatherName = root["weatherName"]?.GetValue<string>() ?? "Sunny";
            st.EnvL = root["envL"]?.GetValue<float>() ?? 0f;
            st.EnvR = root["envR"]?.GetValue<float>() ?? 0f;
            st.EnvLow = root["envLow"]?.GetValue<float>() ?? 0f;
            st.EnvHigh = root["envHigh"]?.GetValue<float>() ?? 0f;
            st.LightR = (byte)Math.Clamp(root["lightR"]?.GetValue<int>() ?? 0, 0, 255);
            st.LightG = (byte)Math.Clamp(root["lightG"]?.GetValue<int>() ?? 0, 0, 255);
            st.LightB = (byte)Math.Clamp(root["lightB"]?.GetValue<int>() ?? 0, 0, 255);
            st.TrigScale = root["trigScale"]?.GetValue<float>() ?? 0.8f;
            st.SpkEnabled = root["spkEn"]?.GetValue<bool>() ?? true;
            st.SpkVolume = root["spkVol"]?.GetValue<float>() ?? 0.65f;
            st.TotalEvents = root["totalEvents"]?.GetValue<ulong>() ?? 0;

            if (root["lTrig"] is JsonArray lt && lt.Count >= 5)
                for (int i = 0; i < 5; i++) st.LTrig[i] = lt[i]?.GetValue<int>() ?? 0;
            if (root["rTrig"] is JsonArray rt && rt.Count >= 5)
                for (int i = 0; i < 5; i++) st.RTrig[i] = rt[i]?.GetValue<int>() ?? 0;

            if (root["config"] is JsonObject cfgObj)
                st.ConfigJson = cfgObj.DeepClone() as JsonObject;

            if (root["events"] is JsonArray evArr)
            {
                string nowStr = DateTime.Now.ToString("HH:mm:ss.ff");
                foreach (var n in evArr)
                {
                    if (n is not JsonObject eo) continue;
                    ulong seq = eo["seq"]?.GetValue<ulong>() ?? 0;
                    if (seq > _lastSeq) _lastSeq = seq;
                    st.NewEvents.Add(new EventLogItem
                    {
                        Seq = seq,
                        TimeStr = nowStr,
                        Source = eo["src"]?.GetValue<string>() ?? "",
                        SeId = eo["seId"]?.GetValue<int>() ?? -1,
                        Name = eo["name"]?.GetValue<string>() ?? "",
                        Category = eo["catName"]?.GetValue<string>() ?? "",
                        Preset = eo["preset"]?.GetValue<int>() ?? 0,
                        PresetName = eo["presetName"]?.GetValue<string>() ?? "",
                        Gain = eo["gain"]?.GetValue<float>() ?? 0f,
                        Suppressed = eo["sup"]?.GetValue<bool>() ?? false
                    });
                }
            }
        }
        catch { }
        return st;
    }

    public void ApplyConfig(JsonObject cfg, bool save)
    {
        lock (_lock)
        {
            string flat = cfg.ToJsonString(new JsonSerializerOptions { WriteIndented = false });
            if (IsGameConnected)
                SendPipeCommand($"{{\"cmd\":\"set_config\",\"save\":{(save ? "true" : "false")},\"config\":{flat}}}");
            else if (_offlineStarted)
                try { s2ds_apply_config_json(flat, save ? 1 : 0); } catch { }
        }
    }

    public void SetSeOverride(int seId, bool enabled, int preset, float gain)
    {
        lock (_lock)
        {
            if (IsGameConnected)
                SendPipeCommand($"{{\"cmd\":\"set_override\",\"seId\":{seId},\"enabled\":{(enabled ? "true" : "false")},\"preset\":{preset},\"gain\":{gain:F2}}}");
            else if (_offlineStarted)
            {
                string patch = $"{{\"seOverrides\":{{\"{seId}\":{{\"enabled\":{(enabled ? "true" : "false")},\"preset\":{preset},\"gain\":{gain:F2}}}}}}}";
                try { s2ds_apply_config_json(patch, 1); } catch { }
            }
        }
    }

    public void TestPreset(int preset, float gain = 0.90f, float pan = 0.0f)
    {
        lock (_lock)
        {
            if (IsGameConnected) SendPipeCommand($"{{\"cmd\":\"test_preset\",\"preset\":{preset},\"gain\":{gain:F2},\"pan\":{pan:F2}}}");
            else if (_offlineStarted) try { s2ds_test_preset(preset, gain, pan); } catch { }
        }
    }

    public void TestTrigger(int lm, int l0, int l1, int l2, int l3, int rm, int r0, int r1, int r2, int r3, float dur = 4.0f)
    {
        lock (_lock)
        {
            if (IsGameConnected) SendPipeCommand($"{{\"cmd\":\"test_trigger\",\"leftMode\":{lm},\"l0\":{l0},\"l1\":{l1},\"l2\":{l2},\"l3\":{l3},\"rightMode\":{rm},\"r0\":{r0},\"r1\":{r1},\"r2\":{r2},\"r3\":{r3},\"duration\":{dur:F2}}}");
            else if (_offlineStarted) try { s2ds_test_trigger(lm, l0, l1, l2, l3, rm, r0, r1, r2, r3, dur); } catch { }
        }
    }

    public void TestLightbar(byte r, byte g, byte b, float dur = 1.5f)
    {
        lock (_lock)
        {
            if (IsGameConnected) SendPipeCommand($"{{\"cmd\":\"test_lightbar\",\"r\":{r},\"g\":{g},\"b\":{b},\"duration\":{dur:F2}}}");
            else if (_offlineStarted) try { s2ds_test_lightbar(r, g, b, dur); } catch { }
        }
    }

    public void SimulateSe(int seId)
    {
        lock (_lock)
        {
            if (IsGameConnected) SendPipeCommand($"{{\"cmd\":\"simulate_se\",\"seId\":{seId}}}");
            else if (_offlineStarted) try { s2ds_simulate_se(seId); } catch { }
        }
    }

    public void SimulateMode(int mode)
    {
        lock (_lock)
        {
            if (IsGameConnected) SendPipeCommand($"{{\"cmd\":\"simulate_mode\",\"mode\":{mode}}}");
            else if (_offlineStarted) try { s2ds_simulate_mode(mode); } catch { }
        }
    }

    public void Dispose()
    {
        lock (_lock)
        {
            DisconnectPipe();
            StopHidRelayIfRunning();
            StopOfflineIfRunning();
        }
    }
}
