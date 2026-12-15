// SPDX-FileCopyrightText: 2026 Stoian Alexandru
// SPDX-License-Identifier: MIT
using System.Collections.ObjectModel;
using System.Windows.Input;
using P4SyncBridge;
using P4SyncGui.Services;

namespace P4SyncGui.ViewModels;

/// <summary>Tasks/Today pane over the bridge `tasks` command (existing pim core).</summary>
public sealed class TasksViewModel : ObservableObject
{
    private readonly AppState _app;

    public AppState App => _app;

    public ObservableCollection<string> Rows { get; } = new();
    public ObservableCollection<string> Output { get; } = new();

    public string[] Actions { get; } = { "today", "list" };

    private string _action = "today";
    public string Action
    {
        get => _action;
        set => Set(ref _action, value ?? "today");
    }

    public ICommand RunCommand { get; }

    public TasksViewModel(AppState app)
    {
        _app = app;
        RunCommand = new AsyncRelayCommand(_ => Run());
    }

    private async Task Run()
    {
        Rows.Clear();
        Output.Clear();

        string action = string.Equals(Action, "list", StringComparison.OrdinalIgnoreCase)
            ? "list" : "today";
        var reply = await _app.RunAsync("Tasks: " + action, "tasks",
            new Dictionary<string, object?> { ["action"] = action });
        if (reply?.Ok != true) return;

        foreach (var row in BridgeData.Rows(reply.Data))
            Rows.Add(row.Key + ": " + row.Value);
        foreach (string line in (BridgeData.Shell(reply.Data).Output ?? "")
            .Split('\n'))
        {
            string trimmed = line.TrimEnd('\r');
            if (trimmed.Length > 0) Output.Add(trimmed);
        }
    }
}
