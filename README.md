<h1 align="center">Clarion Extended</h1>
<p align="center">An MCP server inside the Unreal Editor plus automatic Blueprint graph formatting for AI agents</p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/Unreal%20Engine-5.7-black?logo=unrealengine" alt="Unreal Engine 5.7">
  <img src="https://img.shields.io/badge/platform-Win64-lightgrey" alt="Platform: Win64">
  <img src="https://img.shields.io/badge/MCP-Streamable%20HTTP-green" alt="MCP: Streamable HTTP">
</p>

<p align="center">
  <a href="https://www.patreon.com/c/Arbo82"><img src="https://img.shields.io/badge/Patreon-Support%20Clarion%20Extended-F96854?logo=patreon&logoColor=white&style=for-the-badge" alt="Support on Patreon"></a>
  <br>
  Clarion Extended is free and open source. If it saves you time, you can support further work on it on <a href="https://www.patreon.com/c/Arbo82">Patreon</a>.
</p>

---

Clarion Extended is an Unreal Engine editor plugin. It runs an [MCP](https://modelcontextprotocol.io/) server inside the editor, so an AI agent (Claude Code or any MCP client) can read, search and edit assets, and it lays out Blueprint graphs so a human can read them.

The plugin is based on [Claireon 2.2.0](https://github.com/believer-oss/claireon) (MIT). Most of the work went into the Blueprint tools: they are faster, use far fewer tokens, and leave a tidy graph behind instead of a mess.

## Contents

- [Formatting: before and after](#formatting-before-and-after)
- [Before and after: numbers](#before-and-after-numbers)
- [Installation](#installation)
- [What changed compared to Claireon](#what-changed-compared-to-claireon)
- [Reading a graph: JSON vs text](#reading-a-graph-json-vs-text)
- [Editing a graph in one call](#editing-a-graph-in-one-call)
- [Other assets as text](#other-assets-as-text): Anim Blueprints, Behavior Trees, State Trees, Level Sequences, Niagara, PCG, MetaSounds, EQS queries, Sound Cues, widgets, materials and their instances, Data Assets, Blackboards, Enhanced Input, curves, Blend Spaces, Choosers, Proxy Tables, Skeletons, Camera Assets, Landscapes, Data Tables and String Tables
- [Looking at assets and making textures](#looking-at-assets-and-making-textures)
- [Blueprint search](#blueprint-search)
- [Console commands](#console-commands)
- [Tests](#tests)
- [Known issues and roadmap](TODO.md)

## Formatting: before and after

An agent built the graph with nodes placed at random, then `bp_format` laid it out.

**Example 1. BeginPlay, Sequence, health check**

| Before | After |
|---|---|
| ![Before](Docs/Images/format_before_1.jpg) | ![After](Docs/Images/format_after_1.jpg) |

**Example 2. Tick with vector math and a branch**

The shared `float * float` and the `Speed` getter are copied to each reader, so no long wires cross the graph.

| Before | After |
|---|---|
| ![Before](Docs/Images/format_before_2.jpg) | ![After](Docs/Images/format_after_2.jpg) |

## Before and after: numbers

Measured in the same UE 5.7 project: 2249 Blueprints, the largest EventGraph has 1057 nodes.

| What | Claireon | Clarion Extended |
|---|---|---|
| Empty call (`ping`) | ~280 ms | 5-15 ms |
| `python_execute` with no tools | ~290 ms | ~19 ms |
| 10-node graph, reply size | 18,627 chars of JSON | 435 chars of text |
| 40-node graph, reply size | 43,150 chars of JSON | 4,417 chars of text |
| Anim Blueprint with 27 graphs | 27 calls, ~93,000 chars of JSON | 1 call, 15,362 chars of text |
| `tool_search`, 10 results | 5,034 chars of JSON | 1,837 chars of text |
| 5 nodes + a variable + links | 5-10 calls, 2-3 s | 1 call, ~20 ms |
| Same with compile | compile could hang | 140 ms |
| `bp_search`, first search of a session | timed out after 30 s | 0.14-0.4 s |
| `bp_search`, repeated | 3.4 s | 0.14-0.4 s |
| Searching for text that is nowhere | 3.4-27 s | 0.2 s |
| Layout after an agent edit | a mess, manual cleanup needed | tidy, only the changed part |

Speed of the original, of this plugin and of the MCP server that ships with Unreal Engine 5.9, median time over HTTP on the same PC:

| What | Claireon 2.2.0 | Clarion Extended | Unreal 5.9 |
|---|---|---|---|
| New Blueprint: 4 variables, 3 events, ~30 nodes, compile | hangs, 220 ms with the workaround | 78 ms, 1 call | 198 ms, 7 calls |
| Edit of a graph | 67 ms | 25 ms | 92 ms |
| Edit and compile | hangs, 167 ms with the workaround | 70 ms, 1 call | 131 ms, 2 calls |
| Read a graph | 76 ms | 20 ms | 17 ms |
| Smallest call | 64 ms | 19 ms | 17 ms |

- **Hangs:** with the default engine settings Claireon 2.2.0 froze the editor on a compile from Python in both runs. The numbers after it are with `gc.AllowParallelGC 0`, which avoids that deadlock.
- Claireon 2.2.0 and this plugin ran in the same large game project, 5.9 in an empty one. The original does not lay out what it adds, this plugin does.
- Background throttling did not slow these runs. With the default editor settings every call of the original and of 5.9 waits for a throttled frame while the editor is in the background, about 280-330 ms. This plugin turns the throttling off while a client is active.
- The edits are not the same: in 5.9 a number of an existing node changes, in the other two an event with 7 nodes and a variable is added.
- Not counted: the first edit after the editor starts takes up to 2 s, the first edit of a large graph up to 0.5 s, its nodes are measured then.

## Installation

1. Clone the repository into the project's `Plugins` folder:
   ```
   git clone https://github.com/ArtemBoliubash/ClarionExtended Plugins/ClarionExtended
   ```
2. Regenerate project files and build the editor.
3. On editor start the server writes a ready MCP config to `Saved/Claireon/claude-code-mcp.json`. Put its address into the client's `.mcp.json`.

Requirements: Unreal Engine 5.7, Windows, Python Editor Script Plugin enabled.

Internal names are kept from Claireon: module `Claireon`, Python module `claireon`, log category `LogClaireon`, folder `Saved/Claireon`. Old content paths `/Claireon/...` are redirected to `/ClarionExtended/...`.

## What changed compared to Claireon

### Graph formatting
- **Own layout** instead of plain node placement. Exec chains run left to right on straight rows, and a node's main exec output (`then`, `True`) keeps the row. Side branches go down.
- **Data inputs** sit left of the node that reads them, at the height of their pin.
- **No crossings:** pins and wires do not overlap, nodes do not cover other wires.
- **Shared variable getters and pure nodes** are copied to each reader, so no long wires run across the whole graph.
- **Event binding** (the red wire into `Bind Event`) goes through `Create Event` instead of a wire across half the graph.
- **Only what the agent changed is laid out.** `bp_apply_delta` places new and rewired nodes and shifts their neighbours. What runs after an inserted piece moves right or down with its data nodes, an event stays under the event above it. The nodes around an inserted piece keep their place and their inputs as they lie. Manual layout elsewhere in the graph is left alone.
- **Edits in different places stay there.** Every place a script touches is laid out on its own, the nodes after it make room for what was added. A new event or a removed node moves nothing.
- **Comment boxes** wrap their nodes after layout.
- **Reroute nodes** made by the layout keep their ids when the graph is laid out again, the ones placed by hand stay after an edit.

### Tokens
- **`bp_get_graph` returns compact text** instead of JSON: one line per node, then its input sources, changed defaults and exec targets. Pure nodes are written inline as expressions. Graphs are 10-40 times shorter.
- **`bp_inspect_node`** returns text by default too. The old output is available with `format=json`.
- **Edit replies** of all Blueprint tools are a one-line status, `bp_apply_delta` adds the ids of the new nodes. `response_mode=changed` adds the changed nodes as text, at most 40.
- **Reading part of a graph:**
  - `event=` - one event or function with everything it runs;
  - `comment=` - one comment block only;
  - `anchor_node_guid` + `traversal_depth` - the neighbourhood of one node;
  - `changed_only=true` - only what changed since the last read.

- **Reroute knots and unchanged call arguments** are left out of the text, `node_detail_level=full` shows them.
- **Every tool prints as short text.** `print(claireon.any_tool(...))` gives the summary, the text and the values as `name: value` lines, many equal rows become a table. The result stays a dict for scripts: `result["data"]["count"]`, `result.text`. `uobject_inspect` of an Actor Blueprint takes 8,220 characters, as a dict 17,485.
- **An error is one readable message** with its details below, not an escaped dict.
- **`tool_search`** gives a signature and one sentence per tool: 10 results take 1,837 characters, before 5,034. `tool_search(name=...)` explains one tool with a line per parameter, `detail=full` still gives the JSON schema.

### Speed
- **No ~280 ms wait** on every call. The editor throttled its frame rate in the background, and each request waited for the next tick.
- **An edit is laid out without opening the Blueprint.** Node sizes come from hidden widgets and are remembered, so nodes that look the same are measured once. An edit of a graph with 250 nodes takes 6-20 ms, no window pops up and an open graph keeps its view.
- **`print` no longer waits for the disk.** Each printed line used to cost 12 ms, 40 lines half a second.
- **Fixed the hang when compiling a BP through MCP.** It was a Python GIL deadlock during garbage collection.
- **Edits in one call:** `bp_apply_delta` takes a text script and creates all nodes, links, defaults and variables at once.
- **`bp_search` with plain text** searches only the Blueprints that contain the text instead of parsing the whole project. See [Blueprint search](#blueprint-search).

### Reliability and convenience
- **`dry_run=true`** on `bp_apply_delta`: everything runs and is checked, the result is reported, then rolled back.
- **A failed edit** rolls back completely: the package is not left marked as modified, and no empty pinless nodes stay in an open graph.
- **Variables in the same script:** `var X` and `get X` in one script now work together.
- **Node types:**
  - aliases are understood (`DynamicCast`, `Switch`, class names without `K2Node_`);
  - a typo gets a "Did you mean" suggestion.
- **Compile errors** name the node id in the same format as `bp_get_graph`.
- **Python variables** stay between `python_execute` calls: plain values, functions and imports. Unreal objects are dropped so they cannot keep a map loaded.
- **A file checked out by another user** is reported when the Blueprint is opened, not only on save.
- **Reading works while Play In Editor runs:** graphs, properties, search and logs. Edits stay blocked.
- **`python_execute`** no longer breaks multiline strings in the sent code, and traceback line numbers match the code.
- **The reply of a long call is not lost.** Many clients stop waiting after a minute, the editor goes on. It keeps the last five replies that took over 50 seconds, the next call says so and `mcp_last_result()` gives them.
- **Nothing is saved without being asked.** With "Save on Compile" in the editor settings every compile by a tool used to save the asset.
- **Grey placeholder events** of a new Blueprint no longer block `event BeginPlay:` with "already exists".
- **An asset deleted and made again** under the same path is edited, before the old session answered "no longer valid".
- **A Blueprint class** is found by the path of its asset, `/Game/AI/BP_Enemy`.
- **No crash without rendering (`-nullrhi`):** under automation the plugin does not open asset editor windows.

### Safety
- **A web page cannot talk to the server.** Host and Origin are compared exactly, `localhost.example.com` no longer passes, only `application/json` is accepted, and the connection has to come from this PC. With "Require Token" in the settings a client also needs the token from `Saved/Claireon/token.txt`.
- **After a caught crash the tools are off until the editor is restarted**, and they save nothing. The editor shows a notification.
- **A script that fails is an error** with its traceback, not "Execution completed". The map or Play In Editor it asked for is not started.
- **Unsaved work stops a map change** instead of being saved without a question. Play In Editor starts without a save. The old way is a setting.
- **`map_open` leaves the sublevels of the open map alone**, and a refusal comes back to the call that asked for the map.
- **A text script that fails is rolled back** for every asset kind. When something cannot be undone, the reply says so.
- **Broken assets are not saved:** Blueprints, Widget Blueprints, State Trees and materials with compile errors.
- **Ctrl+. stops a running script** from any editor window, even one that catches every exception.
- **A second editor of the same project** gets a free port and says which one. Before it reported the taken port as its own and took over the port file.

### Removed from Claireon

The step by step tools that a text script replaces are gone, so an agent picks from 307 tools and not from 766, and there is one way to do an edit.

| Removed | Use instead |
|---|---|
| `bp_add_node`, `bp_connect_pins`, `bp_set_pin_value`, `bp_add_variable`, `bp_add_function`, `bp_set_property`, `bp_set_cdo_property`, `bp_append_cdo_array_instanced`, `bp_set_gameplay_tags`, `bp_suggest_node`, cursor tools | `bp_apply_delta` |
| Open / close / add / remove / set tools of Behavior Trees, State Trees, Level Sequences, Niagara, PCG, MetaSounds, EQS queries, Sound Cues, materials and material instances | `*_get_text` and `*_apply_delta` of the asset, `asset_create` for a new one |
| Node, state, transition and variable tools of Anim Blueprints | `animbp_get_text`, `animbp_apply_delta` |
| Widget, animation, binding and view model tools of Widget Blueprints | `widgetbp_get_text`, `widgetbp_apply_delta` |
| Row tools of Data Tables, all tools of Blackboards, Input Actions, Input Mapping Contexts, Sound Classes, Sound Mixes, attenuation and concurrency, `audio_inspect` | `uobject_get_text`, `uobject_apply_script`, `asset_create` for a new one |
| The key tools of curve assets, all tools of Blend Spaces, Choosers, Proxy Tables and Proxy Assets | `uobject_get_text`, `uobject_apply_script`, `asset_create` for a new one |
| All tools of Skeletons: sockets, virtual bones, notifies, curves, blend profiles and masks | `uobject_get_text`, `uobject_apply_script` |
| All tools of Camera Assets | `uobject_get_text`, `uobject_apply_script`, `asset_create` for a new one |
| The sculpt, paint, layer, import and spline tools of landscapes | `landscape_get_text`, `landscape_apply_script` |
| The create tools of Data Assets, curves, PCG, MetaSounds, Choosers, Proxy Tables and Camera Assets | `asset_create` |
| The duplicate tools of all kinds but `bp_duplicate` | `unreal.EditorAssetLibrary` |
| `audio_set_audio_property` | `level_set_actor_property` |
| `widgetbp_export_widgets`, `widgetbp_import_widgets` | `widgetbp_get_text`, its text can be pasted |
| Instructions about branches, pull requests and proposals | not about Unreal |
| The chat window in the editor and the feedback tab of the panel | any MCP client; the activity log and the emergency stop (Ctrl+. in the panel) stay |
| Every `*_apply_spec` tool and the `spec_json` mode of `bp_diff` | the text scripts |
| `nodes` / `connections` / `disconnect` JSON arrays of the edit tools | their `script` |
| `feedback_submit` and the reminder to call it | not needed |
| Old Claireon tests and their assets | [Tests](#tests) |

## Reading a graph: JSON vs text

The same graph as in example 1. `bp_get_graph` used to return 18,627 characters of JSON. Here is its beginning, one node out of ten:

```json
{
  "node_id": "887F9090-492F-62E4-1213-4A9FABCAF4F6",
  "node_class": "K2Node_Event",
  "node_type_alias": "EventOverride",
  "node_title": "Event BeginPlay",
  "position": { "x": 0, "y": 0 },
  "event_reference": {
    "member_name": "ReceiveBeginPlay",
    "member_parent": "/Script/Engine.Actor",
    "self_context": false
  },
  "is_override": true,
  "pins": [
    { "pin_name": "OutputDelegate", "pin_type": "delegate", "direction": "output", "connection_count": 0 },
    { "pin_name": "then", "pin_type": "Exec", "direction": "output", "connection_count": 1,
      "linked_to": [ { "node_id": "96C4D81E-466D-6AFE-568B-8F8EEDF8C245", "pin_name": "execute" } ] }
  ]
}
```

Now the whole graph takes 435 characters:

```
82A724B8 Event BeginPlay event=ReceiveBeginPlay
  then -> 49D1622A
49D1622A Sequence {Sequence}
  then_0 -> FE0B35F5
  then_1 -> 2B1FF4DC
FE0B35F5 Branch {Branch}
  Condition <- Health / MaxHealth < 0.25
  then -> B72AC038
  else -> D16401A3
B72AC038 Print String fn=KismetSystemLibrary.PrintString
  InString = Low health
D16401A3 Set bIsDead set=bIsDead
  bIsDead = false
2B1FF4DC Delay fn=KismetSystemLibrary.Delay
  Duration = 0.5
```

A pure node with one reader has no line of its own, it is written into that reader as an expression.

This text can be pasted back into `bp_apply_delta` as a script. Pasted into the same graph it changes nothing, pasted into another Blueprint it creates the same nodes there.

## Editing a graph in one call

In Claireon every node, link and pin value took its own call. Each call cost ~280 ms plus tokens for the reply. Now it is one script:

```python
claireon.bp_apply_delta(asset_path="/Game/BP_Enemy", graph_name="EventGraph", compile=True, script='''
var Health real default_value=100
var MaxHealth real default_value=100
var bIsDead bool

event ReceiveBeginPlay():
    if Health / MaxHealth < 0.25 and not bIsDead:
        PrintString("Low health")
        bIsDead = true
    else:
        Delay(0.5)
''')
```

The same script can name nodes, wire pins and edit what is already in the graph:

```
b = Branch
b.Condition <- (Health - 10) * 2 <= MaxHealth     # an expression makes the pure nodes behind the pin
96C4D81E.then_1 -> b                              # ids come from bp_get_graph
2B1FF4DC.Duration = 1.5
cut 82A724B8.then
del D16401A3
```

- **Expressions:** `+ - * / %`, comparisons, `and` / `or` / `not`, calls (`Func(a, Pin=b)`, `Class.Func()`), members (`Target.Health`, `Target.GetActorLocation().Z`), `Cast(Class, obj)`, `self`.
- **Statements:** `if` / `elif` / `else`, `for item in Array:`, `for i in 0 to 5:`, `while`, `break`, `return`, `let x = ...`, `Var = value`, `obj.Var = value`, `+=`, `-=`.
- **Where statements go:** `event Name(Param: type):` starts an event, `after node:` or `after node.pin:` puts lines into an existing chain and keeps what ran next, `body:` fills the function named by `graph_name`.
- **Component events, timelines and dispatchers:** `event Box.OnComponentBeginOverlap(OtherActor):`, `t = Timeline timeline_name=Fade length=2`, `b = AddDelegate delegate_name=OnDestroyed`.
- **Async nodes** (`AsyncLoadPrimaryAsset`, `ListenForGameplayMessages` and others) are created by name, with their dedicated node class where the engine has one.
- Replacing an expression or cutting a link removes the pure nodes nothing reads any more.
- An error has a stable code and names the script line: `[unknown-pin] script line 12: ...`. The valid pins are listed.
- `default Health = 50` and `default Mesh.CastShadow = false` set values of the class and its components, `default Tags += Enemy` adds an array element. A component of the parent Blueprint gets the value in this Blueprint only.
- `asset /Game/BP_A /Game/BP_B [graph=Name]` lines edit several Blueprints in one call. Every asset is checked first, so a mistake in one leaves all as they were.
- `save=True` compiles and saves. A read-only file is checked out from source control first; if another user holds it, the reply says who.
- `revision` (from `bp_get_graph` or the last edit) makes the edit fail with `[stale-graph]` if the graph changed in between.
- New nodes are laid out in place, no separate `bp_format` needed.
- `dry_run=True` checks the script and changes nothing.
- `compile=True` compiles right away, errors come with node ids.
- The reply lists only the changed nodes, in the same text format.

## Other assets as text

### Behavior Trees

`behaviortree_get_text` returns a tree as indented text, and the same text is the script of `behaviortree_apply_delta`. Filling an empty tree:

```python
claireon.behaviortree_apply_delta(asset_path="/Game/AI/BT_Enemy", save=True, script='''
Root
  Selector
    Sequence as attack
      @BTDecorator_Blackboard
        BlackboardKey = TargetActor
      BTTask_MoveTo
        AcceptableRadius = 120
      BTTask_Wait
        WaitTime = 0.5
''')
```

- `#id` names a node that is in the tree already. Written under another node it moves there, `del #id` removes it, `at 0` sets its place in the row.
- `@Class` adds a decorator or a service.
- Nodes are placed without overlaps, loose service and decorator copies are cleaned up.
- The script runs on a copy first, a mistake leaves the tree as it was. `dry_run=True` stops there.
- Trees made by a version before 24 December 2026 are empty in a cooked build. The next edit repairs them, a script with only the line `Root` is enough, then save the tree.

### State Trees

`statetree_get_text` and `statetree_apply_delta`:

```
Parameters.Pause:float = 2.5
#Root
  State as Idle
    StateTreeDelayTask as Wait
      Duration <- Parameters.Pause
    Transition
      State = #Chase
      StateTreeCompareFloatCondition
        Left <- #Wait.Duration
        Right = 7
  State as Chase
    StateTreeDelayTask
      bRunForever = true
```

- Conditions, tasks and considerations are written by class under their state, conditions of a transition under the transition. The kind decides the list they go to.
- `Property <- source` binds. A source is `#id.Property`, `#state.Parameters.Name`, `#transition.Event`, `Parameters.Name` or context data by name. A source that does not run before the node is refused with the list of those that do.
- Not indented: parameters of the tree, global tasks, evaluators and `Schema.Name = value`.
- `#Idle` finds a state by name, `#Chase at 0` moves it, `#Idle as Rest` renames it.
- `compile=True` lists the messages of the State Tree compiler.
- Property functions are written as calls: `Duration <- AddFloat(Left=#Wait.Duration, Right=2)`, one inside of another too. `Speed -> Parameters.Name` sends an output into a parameter.

### Level Sequences

`level_sequence_get_text` and `level_sequence_apply_delta`:

```
DisplayRate = 30
Playback = 0..150
Spawnable:CineCameraActor as Cam
  3DTransformTrack
    Section
      Location.X = -300
      Keys.Location.Z = 0: 100 | 30: 200 linear | 2.5s: 250 constant
Possessable as Door
  Actor = BP_Door
  Possessable as DoorMesh
    FloatTrack
      Property = LDMaxDrawDistance
      Section
        Range = 10..60
        Keys = 10: 500 | 60: 0
CameraCutTrack
  Section
    CameraBindingID = #Cam
EventTrack
  Section
    Keys = 30: OpenDoor | 90: CloseDoor
```

- `Keys.Channel = ` replaces the keys of a channel, `+=` adds or changes single ones, `del Keys.Location.Z[30]` removes one. `Location.X = 5` is the value without keys.
- After a value: `linear`, `constant`, `auto`, `user <slope per second>`, `break <in> <out>`, nothing is the smart auto of the editor.
- `0..20: 5` is a key on every frame, baked animation gets short this way. A channel with more than `max_keys` keys is only counted.
- `Actor = Label` binds an actor of the open level, a component is found by its name in the actor above. `Template.X = value` changes the object of a spawnable.
- An event with pins takes values, `30: OpenDoor(Speed=2)`. One that does not exist is made in the director Blueprint without pins and named in the reply. `bp_get_graph` and `bp_apply_delta` open that Blueprint at the path of the sequence.
- `Folder = Lights/Key` under a binding or a track sorts it into a folder, `Marks = 30: "Door" | 60: "Cut" fence` sets the marked frames. A new channel of a material track is made by its keys: `Keys.Glow = `, `Keys.Tint.R = `.
- The script runs on a copy first, a mistake leaves the sequence as it was. An open Sequencer shows the changes at once.
- Five real sequences take 27,777 characters with all keys up to 40 per channel, `level_sequence_inspect` 55,683.

### Niagara

`niagara_get_text` and `niagara_apply_delta`:

```
User.Tint:color = (R=1,G=0.5,B=0.25,A=1)
User.Rate:float = 25
Emitter as Sparks
  bLocalSpace = true
  EmitterUpdate
    EmitterState
    SpawnRate
      SpawnRate <- User.Rate
  ParticleSpawn
    InitializeParticle
      Lifetime = 2.5
      Color <- User.Tint
    SetParameters
      Particles.Heat:float = 3
    AddVelocity
      Velocity <- RandomRangeVector
        Minimum = (X=-10,Y=-10,Z=50)
  ParticleUpdate
    ParticleState
    ScaleColor
      Scale Alpha <- FloatFromCurve
        FloatCurve <- NiagaraDataInterfaceCurve
          Curve = 0: 1 | 0.5: 0.25 linear | 1: 0
    SolveForcesAndVelocity
  SpriteRenderer
    Alignment = VelocityAligned
```

- Modules are written by script name under their stack, renderers by class under the emitter, in the order they run. `EventHandler` and `SimulationStage` are stacks too.
- `Input = value` or `Input <- source`. A source is a parameter (`User.Rate`, `Particles.Age`), a dynamic input with its own inputs below, a data interface or `hlsl "expression"`.
- `Emitter` is an empty new emitter, the name or path of an emitter asset instead of it copies that one.
- `#ScaleColor at 0` moves a module inside its stack, `Enabled = false` switches it off, `del Input` returns the default, `del #id` removes a node.
- Only changed inputs are shown, `defaults=True` lists all of them. A value that a mode of the module hides is reported, it has no effect.
- `Version = 1.0` under a module keeps an older version of its script. `Default.Particles.Heat:float = 1` is the value of a parameter that nothing has set.
- The text of one system pasted into another makes the same system there. Scratch modules are the exception, they have to be copied in the editor first.
- The script runs on a copy first, a mistake leaves the system as it was. `compile` is on by default and lists the errors of the Niagara compiler.

### PCG

`pcg_get_text` and `pcg_apply_delta`:

```
Parameters.Density:double = 0.5
SurfaceSampler as Points
  Surface <- #Input.In
  PointsPerSquaredMeter <- #Density.Density
UserParameterGet as Density
  Parameter = Density
MetadataMaths as Half
  Operation = Multiply
  InB:Double = 0.5
  InA <- #Points.Out
Subgraph as Sub
  Subgraph = /Game/PCG/PCG_Rocks
  Parameters.Amount = 3
  In <- #Half.Out
Output
  Out <- #Half.Out, #Sub.Out
```

- `Pin <- #a.Out, #b.Out` replaces all links of the pin, `Pin <- None` cuts them. The order of the nodes is free.
- `Pin:Type = value` is the value of a pin without a link.
- `Parameters.Name:type = value` makes a graph parameter. Under a subgraph node `Parameters.Name = value` overrides one of its graph.
- `Settings = /Game/...` makes a node use a settings asset. A named reroute is read with `Declaration <- #id`.
- `#id` names a node that is in the graph already, `del #id` removes it. New nodes are laid out.

### MetaSounds

`metasound_get_text` and `metasound_apply_delta`, for Sources and Patches:

```
OutputFormat = Stereo
Inputs.Sounds:WaveAsset:Array = (/Game/Audio/Step_01,/Game/Audio/Step_02)
Inputs.Gain:Float = 0.5
Variables.Last:Float = 0
Array.Random_Get.WaveAsset:Array as Pick
  Next <- Inputs.UE.Source.OnPlay
  In Array <- Inputs.Sounds
Wave_Player.Stereo as Player
  Play <- #Pick.On Next
  Wave Asset <- #Pick.Value
Multiply.Audio_by_Float as Volume
  PrimaryOperand <- #Player.Out Left
  AdditionalOperands <- Inputs.Gain
Outputs.UE.OutputFormat.Stereo.Audio:0 <- #Volume.Out
```

- A node is written by its class name, another MetaSound by its asset path. An unknown class gets similar names in the error.
- `Inputs.Name:Type = value`, `Outputs.Name:Type <- #id.Pin` and `Variables.Name:Type = value` make members of the graph, `Inputs.Name:Type constructor = value` one that is read only at the start.
- `Variables.Name <- #id.Pin` sets a variable, `<- Variables.Name.Delayed` reads its value from the block before.
- `Preset = /Game/Audio/MS_Base` makes a preset, its text is the parent and the inputs it overrides. `del Inputs.Name` takes the value of the parent again.
- `Comment #Note` with `Text = "..."`, `Color = (...)` and `Nodes = #Player, #Volume` makes a comment box around these nodes.
- A preset has the output format of its parent, it takes no `OutputFormat`. `del Interfaces.Name` drops an interface a new source starts with.
- 1,285 real MetaSounds, most of them presets, are read in 5 seconds.

### Anim Blueprints

`animbp_get_text` reads all anim graphs and state machines of an Anim Blueprint, or one of them with `graph=`. `animbp_apply_delta` takes the same text:

```
var Speed float
graph AnimGraph
    m = AnimGraphNode_StateMachine
      Name = Locomotion
    s = AnimGraphNode_Slot
      SlotName = UpperBody
      Source <- m.Pose
    Output <- s.Pose
machine Locomotion
    Entry -> Idle
    state Idle
        p = AnimGraphNode_SequencePlayer
          Sequence = /Game/Anims/Idle
        Output <- p.Pose
    state Run
        p = AnimGraphNode_SequencePlayer
          Sequence = /Game/Anims/Run
          PlayRate <- bind(Movement.PlayRate)
        Output <- p.Pose
    Idle -> Run
        Rule <- Speed > 10
        CrossfadeDuration = 0.3
    Run -> Idle
        Rule <- Speed <= 10
```

- Lines under a graph are those of `bp_apply_delta`. A node also takes its settings (`SlotName = UpperBody`), the pins it needs appear on their own.
- `Pin <- bind(Path)` binds a property to a variable or function, `bind(None)` ends it. `access(Path)` reads a path in an expression.
- `conduit C` has a `Rule`, `alias A` has `States = Idle, Run` or `all`. Between two states with several transitions `Idle -> Run #id` names one.
- `state Idle as Rest` renames, `del Idle` removes a state with its transitions, `del Idle -> Run` one transition.
- Transitions that share a rule name it, the rule is written under the first of them: `SharedRules = "Is Hit"`, `SharedCrossfade = Soft` does the same for the crossfade settings, `= None` ends the sharing.
- `LogicType = TLT_Custom` gives a transition its own blend graph, its lines go under `blend`. The poses of both states are in it already.
- An error anywhere takes the whole script back.
- `bp_get_graph` and `bp_apply_delta` show and take the same settings and bindings for a single graph.

### Widgets

`widgetbp_get_text` and `widgetbp_apply_delta` work the same way for Widget Blueprints:

```
CanvasPanel as Base
  VerticalBox as Column
    Slot.LayoutData = (Offsets=(Left=40,Top=20,Right=300,Bottom=200))
    TextBlock as Title
      Text = "Inventory"
      Slot.Padding = (Bottom=8)
    Button as Close
      TextBlock
        Text = "Close"
```

Property bindings and animations are in the same text:

```
#Title
  Text <- GetTitle
#Bar
  Percent <- Stats.Health
Animation as FadeIn
  Playback = 0..20
  Possessable as Title
    FloatTrack
      Property = RenderOpacity
      Section
        Keys = 0: 0 | 10: 1 linear
  Possessable as Move
    Widget = Title.Slot
```

View models and view bindings (MVVM) too:

```
PlayerStats as Stats
#Bar
  Percent <- Stats.Health
#Title
  Text <- KismetTextLibrary.Conv_IntToText(Stats.Level, MinimumIntegralDigits=3)
#Volume
  Value <- Stats.Volume, TwoWay
#Close
  OnClicked -> Stats.SetLevel(Level=1)
#Stats
  if Level LessThan 5 -> #Bar.SetPercent(InPercent=Stats.Health)
```

- `<-` takes a function or a variable of the Blueprint, also a path into a struct or object. `<- None` ends the binding.
- A path that starts with a view model makes a view binding, `#Widget.Property` reads another widget. After the source come the mode and `disabled`. `del #Stats` removes a view model with its bindings.
- `OnClicked -> Function(Pin=value)` is a view event of a widget or view model, `if Field LessThan 5 -> Function(...)` a view condition (`BetweenInclusive 1 5` takes two values). A pin takes a value or a path, `disabled` turns the line off, `-> None` removes it.
- An animation takes the lines of a Level Sequence. `Widget = Title.Slot` animates the slot, `Widget = self` the whole widget. `Animation #FadeIn as FadeOut` renames, `del Animation #FadeIn` removes.
- `#Title` edits a widget that is there, under another panel it moves. `slot #Name` is a named slot of a user widget.
- Changed text keeps its localization key.
- `compile=True` and `save=True` as in `bp_apply_delta`.
- Trees of 15 real widgets take 42,570 characters, as JSON with properties 364,773.

### Materials

`material_get_text` and `material_apply_delta` do it for materials, material functions and material instances:

```
BlendMode = BLEND_Masked
BaseColor <- #Tint
OpacityMask <- #Color.A
Multiply as Tint
  A <- #Color
  ConstB = 2
VectorParameter as Color
  ParameterName = "Color"
  DefaultValue = (R=1,G=0.5,B=0.25,A=1)
```

- `Input <- #id.Output` connects, `Input <- None` cuts. The order of the expressions is free.
- A link takes math, its expressions are made: `EmissiveColor <- lerp(#Color.RGB, rgb(1, 0.3, 0), saturate(#Mask.R * 2 - 0.5)) * #Power`. There are `+ - * / ^`, channels like `.xy`, and every expression is a function: `Panner(uv(UTiling=2), SpeedX=0.1)`.
- Lines that are not indented belong to the material: its outputs and its properties.
- New expressions get a free place left of what they feed, the rest of the graph stays where it is.
- `Comment as Note` with `Text = "..."` and `Nodes = #Tint, #Color` makes a comment box around these expressions. It follows them when they make room.
- `Composite as Glow` with `Nodes = #Tint, #Color` collapses these expressions, their links go through pins that are made and named on their own. `Inputs = Color, Amount` and `Outputs = Result` set the pins, `#Glow.Result` is an output seen from outside, `#Glow.Inputs.Color` an input seen from inside, `Outputs.Result <- #Tint` feeds an output. `Nodes += #New` adds one, `del #Glow` expands it again.
- The material is compiled once at the end, `compile=True` waits for it and lists the errors.

An instance is its parent, the overrides and the parameters it sets. Material layers are part of the text:

```
Parent = /Game/Materials/M_Wall
BasePropertyOverrides.TwoSided = True
Wetness = 0.4
Use Detail = True
Layer[0]
  Color Tint = (R=0.9,G=0.9,B=0.9,A=1)
Layer[1] = /Game/Materials/ML_Moss, /Game/Materials/MLB_Mask, "Moss"
  Normal Strength = 2
  Blend.Mask Contrast = 5
```

- `del Wetness` takes the value of the parent again, `all=True` also lists the parameters the instance does not set.
- `Layer[2] = Layer, Blend, "Name", hidden` changes a layer or adds one on top, `del Layer[2]` removes it. The parameters of a layer are below it, those of its blend start with `Blend.`.
- In a material the same `Layer[1] = ...` lines are values of a `MaterialAttributeLayers` node.
- 70 real instances take 43,737 characters, with `uobject_get_text` 110,848.

### EQS queries

```
EnvQueryGenerator_SimpleGrid #1f17
  GridSize = 450
  SpaceBetween.DataBinding = AIDataProvider_QueryParams
  SpaceBetween.DataBinding.ParamName = Gap
  EnvQueryTest_Distance #1214
    FilterType = Minimum
    FloatValueMin = 450
  EnvQueryTest_Trace #1869
    Enabled = False
```

- The generators are in the order they are tried, `OnCircle at 0` adds one in front, tests go indented under their generator.
- `Generator = Donut` under a generator replaces it and keeps the tests, `Enabled = False` turns a test off, `SpaceBetween = 50` removes a binding.
- The editor graph is edited, so nothing is lost when the asset is opened later.

### Sound Cues

```
VolumeMultiplier = 0.8
Output
  SoundNodeModulator #fda4
    PitchMin = 0.9
    SoundNodeRandom #cb64
      SoundNodeWavePlayer #383e
        SoundWaveAssetPtr = /Game/Audio/Step_01.Step_01
      SoundNodeDelay #c851
        Input[0] <- #383e
```

- From the output to the wave players, the nodes under a node are its inputs in order. `WavePlayer as Step at 0` adds one in front, `#id` under another node moves it, a node under `Output` becomes the output.
- `Input[0] <- #id` plays a node in a second place, `Input[0] <- None` cuts it. New nodes are placed left of the node they play into.

### Data Assets

`uobject_get_text` and `uobject_apply_script` do the same for the properties of Data Assets and other assets, several in one call:

```
asset /Game/Data/DA_Goblin /Game/Data/DA_Orc
MaxHealth = 150
Attack.Damage = 25
Loot += (Item="Gold",Count=5)
Loot[0].Count = 3
del Tags[2]
```

Blackboards, Input Actions, Input Mapping Contexts, Sound Classes, Sound Mixes, attenuation and concurrency are read and edited the same way:

```
Keys[1].EntryName = TargetActor
Keys[1].KeyType = BlackboardKeyType_Object
Keys[1].KeyType.BaseClass = /Script/Engine.Actor
```

```
DefaultKeyMappings.Mappings[0].Action = /Game/Input/IA_Look.IA_Look
DefaultKeyMappings.Mappings[0].Key = Mouse2D
DefaultKeyMappings.Mappings[0].Modifiers[0] = InputModifierNegate
DefaultKeyMappings.Mappings[0].Modifiers[0].bX = False
```

- `Items[N]` one past the end adds an element, so the text of one asset can be pasted into an empty one.
- `Map["Key"].Member = value` sets a value of a map, `del Map["Key"]` removes it.
- A class name as a value makes an object inside the asset, its properties follow with their path.

### Curves

The same two tools. A key is `time: value`, then how it goes on to the next one (nothing for an automatic curve, `linear`, `constant`, `user 2`, `break -1 2`):

```
Keys = 0: 0 | 0.5: 1 linear | 2: 0 constant
Infinity = Constant, Cycle
```

- A color or vector curve has `Keys.R`, `Keys.X` and so on, a Curve Table has `Keys.RowName`.
- `Keys += 1: 0.5` adds a key or changes the one at that time, `del Keys[0.5]` removes it, `del Keys.RowName` removes a row of a table.

### Blend Spaces

```
BlendParameters[0] = (DisplayName="Speed",Max=600,GridNum=4)
SampleData += (Animation=/Game/Anims/Walk.Walk,SampleValue=(X=150))
SampleData[0].SampleValue.X = 0
```

- `asset_create` takes the `skeleton` of a new one. A sample of another skeleton or two samples at one place are an error, nothing is changed then.

### Choosers and Proxy Tables

Columns, rows and nested tables of a Chooser are text too, a value goes under its row:

```
OutputObjectType = /Script/Engine.AnimSequenceBase
column Speed = FloatRange <- CharacterMovement.MaxWalkSpeed
column bIsCrouched = Bool <- bIsCrouched
row 0 = /Game/Anims/Walk.Walk
  Speed = 0..300
row 1 = table Crouched
  bIsCrouched = true
fallback = /Game/Anims/Idle.Idle
table Crouched
column Speed = FloatRange <- CharacterMovement.MaxWalkSpeed
row 0 = /Game/Anims/CrouchWalk.CrouchWalk
```

- `row = ...` adds a row, `row at 0 = ...` puts it first, `row 3 at 0` moves one, `del row 3` removes one. Row numbers are those that were read, whatever the script did before.
- `table Name` switches to a nested table and makes a new one, `table` alone goes back to the main one.
- A binding is checked: the property has to be there and fit the type of the column.
- A Proxy Table has its entries as plain values: `Entries[0].Proxy = ...`, `Entries[0].ValueStruct = /Script/Chooser.AssetChooser(Asset=...)`.

### Skeletons

```
retarget pelvis = Skeleton children
virtual bone VB hand = hand_r -> hand_l
slot UpperBody = Body
notify Step, Land
curve Smile, Frown = morph
socket Grip = hand_r
    RelativeLocation = (X=1,Y=2,Z=3)
profile UpperMask = BlendMask
    spine_02 = 1 children
```

- `children` after a value takes the bones below too.
- `rename socket Grip = Hold` renames, `del curve Smile, Frown` removes. The bones are listed with `filter="bone"`.

### Camera Assets

Camera rigs, camera assets and camera shakes. A node is made by its class name:

```
RootNode = ArrayCameraNode
RootNode.Children[0] = AttachToPlayerPawnCameraNode
RootNode.Children[1] = BoomArmCameraNode
RootNode.Children[1].BoomOffset = (X=-300,Y=40,Z=60)
EnterTransitions[0] = CameraRigTransition
EnterTransitions[0].Blend = SmoothBlendCameraNode
param Boom = RootNode.Children[1].BoomOffset
```

- `param Name = Path` exposes a value of a node, `preblended` can follow. It stays with its node when that one moves.
- `move RootNode.Children[2] to 0` changes the order, `del RootNode.Children[1]` removes a node.
- The rig is built after the script, its errors are in the reply.

### Landscapes

`landscape_apply_script` works in the open level, everything is in world units:

```
create Ground size 505 at (0, 0, 0)
raise (1000, 0) radius 800 by 500
flatten (-2000, 0) radius 800 to 350 falloff 0.2
smooth (0, 0) radius 1500
layer Grass = /Game/Landscape/Grass_LayerInfo
paint Grass (0, 0) radius 1000 strength 0.5
edit layer Road = splines
point 0 = (-5000, -4000)
point 1 = (0, -4500, 400)
    Width = 600
segment 0 = 0 -> 1
```

- `lower`, `erase`, `hole` and `fill` are the other brushes. `all` in place of `(X, Y) radius R` is the whole landscape.
- `import height "C:/Height.png"` and `import Grass "C:/Grass.png"` take a file.
- Lines below `edit layer Name` work in this layer. `apply splines` presses the splines into the ground once.
- An error takes the whole script back, `dry_run=True` only tries it. A hole needs a material with a Landscape Visibility Mask, without it the script says so.

### Data Tables and String Tables

The same two tools, a Data Table has its rows and a String Table its strings as text:

```
row Goblin
  Health = 50
  Loot = (Item="Gold",Count=5)
del row Orc
```

```
Menu.Start = "Start game"
del Menu.Old
```

- A row that is not there is made, only the columns that differ from the default are listed. `filter="Goblin"` reads only the rows that contain the text.

## Looking at assets and making textures

`asset_preview` takes a picture of a material, a Niagara system, a mesh, an animation, a texture or an Actor Blueprint and saves it as a PNG. An agent that can read images sees what it made and can fix it.

```python
claireon.asset_preview(asset_path="/Game/FX/NS_Fire", times="0.3, 0.8, 1.5, 2.5")
```

![A fire at four moments](Docs/Images/preview_fire.png)

- `times` gives one column per second of an effect, an animation or a moving material, `views="-135 -20; 45 -20"` one row per `yaw pitch` of the camera.
- `shape` is what a material is put on: `sphere`, `cube`, `plane`, `cylinder` or a mesh. `background` is `black`, `grey` or `sky`.
- The camera finds the effect on its own, also when the bounds of the system are wrong. Alpha of a texture is a second cell.

`texture_apply_script` makes textures from patterns and math. All patterns tile, four maps of 1024 take a third of a second:

```
size 1024
stone = bricks(4, 8) * (0.7 + 0.3 * brick_id(4, 8))
height = stone * 0.8 + noise(16, 6) * 0.2
/Game/Textures/T_Wall_D = ramp(height, #1c1a18, 0.3, #5c5248, #a09078)
/Game/Textures/T_Wall_N = normal(height, 2)
/Game/Textures/T_Wall_ORM = rgb(ao(height), 0.95 - 0.3 * height, 0)
```

- The ending of the name sets compression and sRGB, `as normal`, `mask`, `grey`, `height`, `ui` or `color` says it directly.
- `frames 8x8` makes a flipbook: `t` goes from 0 to 1 over the frames and `noise(3, phase=t)` loops. The fire above is made this way.
- `load("C:/Photo.png")` or `load("/Game/Textures/T_Photo")` starts from a picture, `seamless(...)` makes it tile, `normal(grey(...))` makes a normal map from it. `"C:/Out.png" = ...` writes a file.
- `tool_search(name="texture_apply_script")` lists the functions. `texture_get_text` gives the script of a texture, change it and run it again.

`image_generate` draws a picture from a description with a model that runs on this computer, without an account or a key. `imagine(...)` uses it in a texture script:

```
size 1024
wall = imagine("mossy stone wall, top down, even light, no shadows", seed=3)
/Game/Textures/T_Moss_D = wall
/Game/Textures/T_Moss_N = normal(blur(grey(wall), 0.002), 3)
```

- Nothing is downloaded on its own. `image_model_setup` lists the files with size, source and licence, `action="download"` gets them after the user agreed: 9.4 GB, [stable-diffusion.cpp](https://github.com/leejet/stable-diffusion.cpp) (MIT) with [Z-Image-Turbo](https://huggingface.co/Tongyi-MAI/Z-Image-Turbo) (Apache 2.0). Every file is checked against its SHA-256.
- The program starts for a picture and ends after it. The same words, size and seed give the picture from the disk.
- The folder of the model is set in Editor Preferences > Plugins > Claireon, several projects can share one.

## Blueprint search

`bp_search` with plain text:

1. Uses the search data already saved in each asset to pick the Blueprints that contain every word of the query. About 0.2 s for the whole project, nothing is loaded.
2. Opens only those Blueprints and searches nodes, pins, values, variables and components. Blueprints that are already open are searched as they are, unsaved edits included.

```
/Game/Blueprints/AI/BTT_Attack (2)
  var AttackCooldown Blackboard Key Selector Structure
  EventGraph BB7E45D9 Get AttackCooldown
```

- Director Blueprints of level sequences are searched too.
- `assets_only=true` - only the list of Blueprints and match counts.
- `asset_path` - search one Blueprint.
- `path_filter` - search one folder.
- `Nodes("Name")` / AND / OR / NOT syntax, the `functions`/`macros`/`properties` filters and `engine=true` use the standard Find in Blueprints.

## Other tools

- `uobject_inspect` with a `filter` returns `Name = value` lines.
- `save_game=true` in a script `var` line or in `bp_set_variable_properties` sets the SaveGame flag.
- `bp_get_properties(include_inherited=true)` lists components with the inherited ones marked.

## Console commands

Layout can be run by hand from the editor console, without an agent or tokens:

| Command | What it does |
|---|---|
| `Claireon.FormatGraph [/Game/Path/BP] [keep_reroutes] [keep_getters]` | Lays out the open graph, or the graph of the given Blueprint |
| `Claireon.ViewGraph X Y Zoom` | Moves the view of the open graph to X, Y with the given zoom |

## Tests

The parts added by Clarion Extended have their own automation tests. They take about two minutes. Many MCP clients wait only a minute for a reply, so run them group by group:

```python
claireon.test_run(testFilter="ClarionExtended.Script", immediate=True)
```

The groups are `Script`, `Read`, `Layout`, `Tools`, `AnimBlueprint`, `BehaviorTree`, `BlendSpace`, `Camera`, `Chooser`, `Curve`, `EQS`, `Landscape`, `Material`, `MetaSound`, `Niagara`, `PCG`, `Preview`, `Sequence`, `Skeleton`, `SoundCue`, `StateTree`, `Texture` and `Widget`. `claireon.test_run(testFilter="ClarionExtended")` runs all of them in the background, `test_poll` tells how it goes.

They also show up in the Session Frontend under `ClarionExtended`.

## Release archive

`python Scripts/Utilities/package_release.py` packs only what a release needs into `Saved/Release`, with a descriptor that lists engine plugins only.

## Known issues and roadmap

Problems we know about, how to work around them today, and what is being fixed now are listed in [TODO.md](TODO.md).

## License

MIT, same as the original [Claireon](https://github.com/believer-oss/claireon). See [LICENSE](LICENSE).
