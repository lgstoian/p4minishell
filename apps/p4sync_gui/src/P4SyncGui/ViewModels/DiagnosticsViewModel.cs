// SPDX-FileCopyrightText: 2026 Stoian Alexandru
// SPDX-License-Identifier: MIT
using System.Collections.ObjectModel;
using System.Windows.Input;
using P4SyncBridge;
using P4SyncGui.Services;

namespace P4SyncGui.ViewModels;

/// <summary>
/// Diagnostics workbench and logs pane. The p4diag probe/profile commands and
/// the device sysinfo/logs/config actions all go through the bridge; the GUI
/// never touches the device directly and malformed replies are shown as
/// explicit errors instead of crashing or inventing a verdict.
/// </summary>
public sealed class DiagnosticsViewModel : ObservableObject
{
    private readonly AppState _app;

    public AppState App => _app;

    public ObservableCollection<string> Rows { get; } = new();

    // -- p4diag probe/profile workbench -----------------------------------
    public ObservableCollection<string> Probes { get; } = new();
    public ObservableCollection<DiagCheck> Checks { get; } = new();
    public ObservableCollection<string> DiagArtifacts { get; } = new();

    private string _selectedProbe = "";
    public string SelectedProbe
    {
        get => _selectedProbe;
        set => Set(ref _selectedProbe, value ?? "");
    }

    private string _profile = "full";
    public string Profile
    {
        get => _profile;
        set => Set(ref _profile, value ?? "");
    }

    private string _artifactDirectory = "";
    public string ArtifactDirectory
    {
        get => _artifactDirectory;
        set => Set(ref _artifactDirectory, value ?? "");
    }

    private string _diagStatus = "Ready. List probes, select one and run it, or run the full profile.";
    public string DiagStatus
    {
        get => _diagStatus;
        private set => Set(ref _diagStatus, value);
    }

    private string _artifactsDirectory = "(no diagnostics run yet)";
    public string ArtifactsDirectory
    {
        get => _artifactsDirectory;
        private set => Set(ref _artifactsDirectory, value);
    }

    private string _output = "(no diagnostic run yet)";
    public string Output
    {
        get => _output;
        private set => Set(ref _output, value);
    }

    public string[] Actions { get; } = { "sysinfo", "logs-save", "logs-trace" };

    private string _action = "sysinfo";
    public string Action
    {
        get => _action;
        set => Set(ref _action, value ?? "sysinfo");
    }

    public ICommand RunCommand { get; }
    public ICommand ConfigGetCommand { get; }
    public ICommand ListProbesCommand { get; }
    public ICommand RunProbeCommand { get; }
    public ICommand RunFullProfileCommand { get; }

    public DiagnosticsViewModel(AppState app)
    {
        _app = app;
        RunCommand = new AsyncRelayCommand(_ => Run());
        ConfigGetCommand = new AsyncRelayCommand(_ => RunConfigGet());
        ListProbesCommand = new AsyncRelayCommand(_ => RunDiag("probes"));
        RunProbeCommand = new AsyncRelayCommand(_ => RunDiag("run"));
        RunFullProfileCommand = new AsyncRelayCommand(_ => RunDiag("report"));
    }

    private async Task RunDiag(string action)
    {
        if (action == "run" && string.IsNullOrWhiteSpace(SelectedProbe))
        {
            DiagStatus = "Select a probe first (use List probes).";
            _app.AddLog("warn", "Diagnostics: no probe selected");
            return;
        }

        string profile = string.IsNullOrWhiteSpace(Profile) ? "full" : Profile.Trim();
        var args = new Dictionary<string, object?> { ["action"] = action };
        if (action == "run")
            args["probe"] = SelectedProbe.Trim();
        else if (action == "report")
            args["profile"] = profile;
        if (!string.IsNullOrWhiteSpace(ArtifactDirectory))
            args["out"] = ArtifactDirectory.Trim();

        if (action != "probes")
        {
            Checks.Clear();
            DiagArtifacts.Clear();
            ArtifactsDirectory = "(running...)";
        }
        DiagStatus = action switch
        {
            "probes" => "Listing probes...",
            "run" => "Running probe " + SelectedProbe.Trim() + "...",
            _ => "Running profile " + profile + "...",
        };

        var reply = await _app.RunAsync("Diagnostics: diag " + action, "diag", args);
        if (reply is null)
        {
            DiagStatus = "Diagnostics failed: " + (_app.LastError ?? "no bridge reply");
            return;
        }
        if (reply.Ok != true)
        {
            string error = string.IsNullOrWhiteSpace(reply.Error)
                ? (_app.LastError ?? "bridge reported a failure")
                : reply.Error!;
            DiagStatus = "Diagnostics failed: " + error;
            return;
        }

        var report = BridgeData.Diag(reply.Data);
        if (!string.IsNullOrWhiteSpace(report.Error))
        {
            DiagStatus = "Diagnostics error: " + report.Error;
            return;
        }

        if (action == "probes")
        {
            Probes.Clear();
            foreach (string name in report.Probes) Probes.Add(name);
            if (Probes.Count == 0)
            {
                DiagStatus = "p4diag returned no probes.";
                return;
            }
            if (string.IsNullOrWhiteSpace(SelectedProbe) || !Probes.Contains(SelectedProbe))
                SelectedProbe = Probes[0];
            DiagStatus = $"p4diag listed {Probes.Count} probe(s).";
            return;
        }

        Checks.Clear();
        foreach (var row in report.Checks) Checks.Add(row);
        DiagArtifacts.Clear();
        foreach (string artifact in report.Artifacts) DiagArtifacts.Add(artifact);

        ArtifactsDirectory = !string.IsNullOrWhiteSpace(report.ArtifactsDir)
            ? report.ArtifactsDir
            : (!string.IsNullOrWhiteSpace(ArtifactDirectory)
                ? ArtifactDirectory.Trim()
                : "(bridge default / not reported)");

        string label = action == "report"
            ? (string.IsNullOrWhiteSpace(report.Profile) ? profile : report.Profile)
            : (string.IsNullOrWhiteSpace(report.Probe) ? SelectedProbe.Trim() : report.Probe);
        string verdict = report.Ok == true ? "PASS" : report.Ok == false ? "FAIL" : "UNKNOWN";
        string summary = string.IsNullOrWhiteSpace(report.Summary) ? "" : " - " + report.Summary;
        DiagStatus = $"{label}: {verdict}{summary} ({Checks.Count} row(s))";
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
