// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ClaireonSettings.generated.h"

/**
 * Live-editable settings for Claireon.
 * All values are read fresh on each API call — change in Editor Preferences,
 * take effect immediately with no recompile or editor restart.
 *
 * Found at: Editor Preferences > Plugins > Claireon
 */
UCLASS(Config=EditorPerProjectUserSettings, meta=(DisplayName="Claireon"))
class UClaireonSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    UClaireonSettings();

    /** Get the singleton. Safe to call from game thread. */
    static const UClaireonSettings* Get();

    // --- Emergency Stop ---

    /**
     * How long (seconds) the server remains in user-stop mode after Ctrl+.
     * Resets on each incoming tools/call, auto-clears when requests stop.
     */
    UPROPERTY(Config, EditAnywhere, Category="Emergency Stop",
        meta=(DisplayName="User Stop Cooldown (seconds)", ClampMin=1, ClampMax=30))
    float UserStopCooldownSeconds = 5.0f;

    // --- Python Execution ---

    /**
     * Watchdog timeout for a single python_execute call (seconds).
     * After this many seconds the watchdog injects a TimeoutError into the
     * Python interpreter; the game thread unblocks once Python processes it.
     *
     * Limitations:
     *   - The injection fires between Python bytecodes only. A blocking C
     *     extension call (e.g. a slow claireon.* tool) will not be interrupted
     *     mid-call; the error surfaces when that call returns to Python.
     *   - Set to 0 to disable the watchdog entirely (not recommended -- a
     *     hung script will freeze the editor until it is killed).
     *
     * Must be less than the proxy's HEARTBEAT_STALENESS_SECONDS (180 s) so the
     * session is not evicted before the watchdog fires.
     */
    UPROPERTY(Config, EditAnywhere, Category="Python Execution",
        meta=(DisplayName="Python Execution Timeout (seconds)", ClampMin=0.0, ClampMax=120.0))
    float PythonExecutionTimeoutSeconds = 60.0f;

    // --- Search ---

    /** Timeout in seconds for Blueprint search (Find in Blueprints). Increase if FiB index is slow to build. */
    UPROPERTY(Config, EditAnywhere, Category="Search",
        meta=(DisplayName="Blueprint Search Timeout (seconds)", ClampMin=5.0, ClampMax=300.0))
    float BlueprintSearchTimeoutSeconds = 60.0f;

    // --- PIE ---

    /** Net modes to hide from the pie_start tool's netMode parameter.
     *  Any mode listed here cannot be selected by MCP callers.
     *  Valid values: "Standalone", "ListenServer", "DedicatedServer", "Client" */
    UPROPERTY(Config, EditAnywhere, Category="PIE",
        meta=(DisplayName="Disabled PIE Net Modes"))
    TSet<FString> DisabledPIENetModes;

    // --- Auto-Save ---

    /** Master toggle for automatic pre-mutation saves.
     *  When enabled, dirty packages are saved before crash-risk operations. */
    UPROPERTY(Config, EditAnywhere, Category="Auto-Save",
        meta=(DisplayName="Enable Auto-Save"))
    bool bEnableAutoSave = true;

    /** Save dirty packages before each Python execution. Setting this to true will attempt to save assets nearly every time the MCP server is used. Defaulting to false as of April 9, 2026 since this would be perhaps surprising new behavior rather than a helpful default. If this changes let's switch it! */
    UPROPERTY(Config, EditAnywhere, Category="Auto-Save",
        meta=(DisplayName="Auto-Save Before Python Execution",
              EditCondition="bEnableAutoSave"))
    bool bAutoSaveBeforePythonExecution = false;

    /** Save dirty packages before a map load or a PIE start asked for by a tool. When off, a map load is refused while there is unsaved work and PIE starts without a save. */
    UPROPERTY(Config, EditAnywhere, Category="Auto-Save",
        meta=(DisplayName="Auto-Save Before Deferred Actions",
              EditCondition="bEnableAutoSave"))
    bool bAutoSaveBeforeDeferredActions = false;

    /** Minimum seconds between auto-saves (debounce). Prevents save-spam during rapid tool calls. */
    UPROPERTY(Config, EditAnywhere, Category="Auto-Save",
        meta=(DisplayName="Auto-Save Debounce (seconds)",
              EditCondition="bEnableAutoSave",
              ClampMin=0.0, ClampMax=60.0))
    float AutoSaveDebounceSeconds = 5.0f;

    // --- Large Results ---

    /** Per-stream threshold (bytes) above which tool result streams spill to disk under
     *  <ProjectSavedDir>/Claireon/Results/.  Streams below this threshold stay inline. */
    UPROPERTY(Config, EditAnywhere, Category="Large Results",
        meta=(DisplayName="Result Spill Threshold (bytes)", ClampMin=1024, ClampMax=10485760))
    int32 ResultSpillThresholdBytes = 8192;

    /** Per-stream hard ceiling (bytes).  Streams above this size are truncated to this limit
     *  on disk with bOverCeiling flagged on the envelope.  Clamp floor is threshold+1. */
    UPROPERTY(Config, EditAnywhere, Category="Large Results",
        meta=(DisplayName="Result Spill Ceiling (bytes)", ClampMin=1025, ClampMax=1073741824))
    int32 ResultSpillMaxBytes = 52428800;

    /** When true, spill directories are never swept on connect and accumulate indefinitely.
     *  When false, spills older than ResultSpillRetentionDays are deleted on connect.
     *  Default is true -- keep everything unless explicitly opted out. */
    UPROPERTY(Config, EditAnywhere, Category="Large Results",
        meta=(DisplayName="Keep Result Spills"))
    bool bKeepResultSpills = true;

    /** Age threshold (days) above which spill subdirectories are swept on connect.
     *  0 = never delete (same effect as enabling Keep Result Spills above).
     *  Only active when Keep Result Spills is unchecked. */
    UPROPERTY(Config, EditAnywhere, Category="Large Results",
        meta=(DisplayName="Result Spill Retention (days)",
              EditCondition="!bKeepResultSpills",
              ClampMin=0, ClampMax=365))
    int32 ResultSpillRetentionDays = 7;

    // --- Claude Code Launch ---

    /** Initial prompt sent to Claude Code on launch.
     *  Defaults to the plugin's shipped connect-and-configure instructions,
     *  which verify the MCP connection and integrate a claireon entry into
     *  the project's .mcp.json for future sessions. The default deliberately
     *  references a file rather than a slash command: before Claireon is
     *  connected, only the user's pre-existing .claude config exists, so a
     *  slash command shipped with this plugin cannot be invoked yet.
     *  Empty = no initial prompt; engineer types their own. */
    UPROPERTY(Config, EditAnywhere, Category="Claude Code Launch",
        meta=(DisplayName="Initial Prompt"))
    FString LaunchInitialPrompt = TEXT(
        "Read Plugins/ClarionExtended/Content/Instructions/ConnectClaireon.md and follow its instructions.");

    /** When true, the launch button passes --dangerously-skip-permissions to Claude Code,
     *  auto-approving every tool call for the entire session. Convenient for engineer
     *  workflows where the initial-prompt skill needs to run unattended (e.g., worktree
     *  init via Bash). All security caveats of skipping permissions apply. */
    UPROPERTY(Config, EditAnywhere, Category="Claude Code Launch",
        meta=(DisplayName="Skip Permission Prompts on Launch"))
    bool bLaunchSkipPermissions = false;

    /** Show the [ Claude Code ] launch button in the Claireon panel status strip.
     *  Disable if you prefer to launch Claude Code another way. */
    UPROPERTY(Config, EditAnywhere, Category="Claude Code Launch",
        meta=(DisplayName="Show Claude Code Button"))
    bool bShowClaudeCodeButton = true;

    // --- Local Image Model ---

    /** Folder of the image model, several projects can share one. Empty is Saved/ClarionImages/Model of the project. */
    UPROPERTY(Config, EditAnywhere, Category="Local Image Model",
        meta=(DisplayName="Model Folder"))
    FString ImageModelFolder;

    // --- Security ---

    /** Refuse calls without the token in Saved/Claireon/token.txt, sent as "Authorization: Bearer <token>".
     *  The Claude Code button passes it on its own, other clients need the header in their config.
     *  Web pages and other computers are refused without it too, it keeps out other users of this computer. */
    UPROPERTY(Config, EditAnywhere, Category="Security",
        meta=(DisplayName="Require Token"))
    bool bRequireToken = false;

    // --- MCP Proxy ---

    /** Whether to front this editor with the always-on MCP proxy.
     *  Default is false: the editor runs in direct-connect mode (Claude talks
     *  directly to the editor's MCP port, no proxy) unless explicitly opted in.
     *  Opting in spawns-or-attaches to the proxy and registers; the proxy
     *  becomes the sole ingress for MCP traffic.
     *  Command-line override: `-EnableMCPProxy` forces this to true regardless of the setting.
     *
     *  Note: even with bEnableProxy=false, the editor auto-promotes into
     *  proxy-attached mode when the SHA port is already held by a Claireon
     *  proxy on 43017. This keeps the toolbar button transparent across
     *  modes; this setting only controls whether StartServer proactively
     *  spawns the proxy. */
    UPROPERTY(Config, EditAnywhere, Category="MCP Proxy",
        meta=(DisplayName="Enable MCP Proxy"))
    bool bEnableProxy = false;

    // ProxyIdleTimeoutSeconds is no longer exposed: the singleton proxy runs
    // until SIGINT/SIGTERM, so the setting has no consumer.

    /** HTTP forward timeout (seconds) the plugin uses when sending MCP traffic to the proxy. */
    UPROPERTY(Config, EditAnywhere, Category="MCP Proxy",
        meta=(DisplayName="Proxy Forward Timeout (seconds)", ClampMin=5, ClampMax=3600))
    int32 ProxyForwardTimeoutSeconds = 600;

    virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
    virtual FName GetSectionName() const override { return TEXT("Claireon"); }
};
