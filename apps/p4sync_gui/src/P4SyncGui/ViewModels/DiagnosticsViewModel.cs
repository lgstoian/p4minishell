// SPDX-FileCopyrightText: 2026 Stoian Alexandru
// SPDX-License-Identifier: MIT
using System.Collections.ObjectModel;
using System.Windows.Input;
using P4SyncBridge;
using P4SyncGui.Services;

namespace P4SyncGui.ViewModels;

/// <summary>
/// Diagnostics/Logs pane. Every action is a bridge command; the GUI never
/// touches the device directly. Output is kept verbatim from the bridge.
/// </summary>
public sealed class DiagnosticsViewModel : ObservableObject
{
    private readonly AppState _app;

    public AppState App => _app;

    public ObservableCollection<string> Rows { get; } = new();

    private string _output = "(no diagnostic run yet)";
    public string Output
    {
        get => _output;
        private set => Set(ref _output, value);
    }

    private string _action = "sysinfo";
    public string Action
    {
        get => _action;
        set => Set(ref _action, value);
    }

    public ICommand RunCommand { get; }
    public ICommand ConfigGetCommand { get; }

    public DiagnosticsViewModel(AppState app)
    {
        _app = app;
        RunCommand = new AsyncRelayCommand(_ => Run());
        ConfigGetCommand = new AsyncRelayCommand(_ => RunConfigGet());
    }

    private async Task Run()
    {
        string cmd = Action switch
        {
            "sysinfo" => "sysinfo",
            "logs-save" => "logs",
            "logs-trace" => "logs",
            "config" => "config",
            _ => "sysinfo",
        };
        var args = new Dictionary<string, object?>();
        if (Action == "logs-save") args["action"] = "save";
        if (Action == "logs-trace") args["action"] = "trace";

        var reply = await _app.RunAsync("Diagnostics: " + Action, cmd, args);
        if (reply?.Ok != true) return;

        Rows.Clear();
        foreach (var row in BridgeData.Rows(reply.Data)) Rows.Add(row.Key + ": " + row.Value);
        Output = BridgeData.Shell(reply.Data).Output;
        if (string.IsNullOrWhiteSpace(Output))
            Output = string.Join(Environment.NewLine, Rows);
        OnPropertyChanged(nameof(Output));
    }

    private async Task RunConfigGet()
    {
        var reply = await _app.RunAsync("Read device config", "config",
            new Dictionary<string, object?> { ["action"] = "get" });
        if (reply?.Ok != true) return;
        Rows.Clear();
        foreach (var row in BridgeData.Rows(reply.Data)) Rows.Add(row.Key + ": " + row.Value);
        Output = string.Join(Environment.NewLine, Rows);
        OnPropertyChanged(nameof(Output));
    }
}
