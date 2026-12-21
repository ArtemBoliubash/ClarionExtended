# Known issues and roadmap

Problems we know about and plan to fix. If you hit one of them, the workaround column shows how to get past it today. Found something that is not listed? Open an issue.

Status: **In progress** - being worked on now, **Planned** - accepted, not started yet.

## Engine versions

| Issue | Workaround | Status |
|---|---|---|
| Only Unreal Engine 5.7 is built and tested; other UE 5 versions are not supported yet | Use UE 5.7 | Planned |
| Plan: build on every UE 5 version from 5.0, guard engine API differences with `ENGINE_MINOR_VERSION` checks, list the tested versions in the README | | Planned |

## Text instead of JSON

The MCP transport stays JSON-RPC. Everything an agent reads and writes moves to compact text: what a tool returns can be pasted back as an edit. JSON parameters stay for the inherited tests and internal calls, but are no longer shown to agents.

| Issue | Workaround | Status |
|---|---|---|
| About 80 tools take JSON arrays or objects (`nodes`, `connections`, `user_defined_pins`, Behavior Tree, State Tree, Niagara, PCG, Material, Widget and sequence specs) | Use the Blueprint `script` where it exists | Planned |
| Assets other than Blueprints are read as JSON | | Planned |
| Plan: one text grammar for every graph: the Blueprint line format (`id Title fn=...`, `pin <- src`, `then -> dst`) for Material, Niagara, PCG and Anim graphs, indented trees for Behavior Trees, State Trees and widgets | | Planned |
| Plan: every tool returns short text and keeps structured data for Python only; `tool_search` shows a short signature and a script example instead of the JSON schema | | Planned |
| Plan, in order: Blueprints (events with parameters, nested expressions), Behavior Trees, Data Assets and properties, widgets, State Trees, level sequences, Material, Niagara and PCG | | Planned |

## Blueprint formatting

| Issue | Workaround | Status |
|---|---|---|
| Formatting only the edited part of a graph can leave a messy layout after several edits in a big event graph | Run `bp_format` on the whole graph, or the `Claireon.FormatGraph` console command | In progress |
| Reroute knots can be recreated with new ids by auto layout, so a knot id read earlier may no longer exist | Read the graph again after an edit before you refer to a knot | Planned |
| Data nodes can be placed on an exec row, so the exec wire runs behind them | Move them by hand or run `bp_format` on the graph | Planned |

## Editing graphs with a script

| Issue | Workaround | Status |
|---|---|---|
| Gameplay Message listeners (`ListenForGameplayMessages`) cannot be created from a script | Create the node with `bp_add_node` (node type `Generic` with the proxy properties), then wire it in the script by its id | In progress |
| `Delay` is not recognised as a node name | Write `KismetSystemLibrary.Delay` | Planned |
| A default value on a wildcard pin (for example the second input of an enum compare) is rejected | Wire the node first, set the value in a second call | Planned |
| A function of the Blueprint being edited cannot be called by its bare name | Write `BP_Name_C.FunctionName` | Planned |
| With `prefer_local_gets` the variable getter written in the script stays in the graph unconnected | Delete it after the edit, or pass `prefer_local_gets=false` | Planned |
| New variables are created as Instance Editable | Clear the flag with `bp_set_variable_properties` | Planned |
| `real` is not accepted as a variable type | Use `float` | Planned |
| A wrong "class not found" warning is shown for some library functions that are in fact created correctly | Check the graph after the edit, the node is usually fine | Planned |
| An exec chain into a macro such as `ForEachLoop` looks for an `execute` pin, macros name it `Exec` | Wire it explicitly: `ev.then -> loop.Exec` | Planned |
| A custom event cannot get parameters from a script | Pass the event in the JSON `nodes` list with `user_defined_pins` | Planned |
| A failed script prints every rolled back node, several KB of noise | Read only the first line of the error | Planned |
| Plan: shorter replies to edits, only status, id map and errors unless the changed text is asked for | | Planned |
| Plan: `event Name in=Param:type` for custom event parameters, like `func` | | Planned |
| Plan: error lines with a stable code and the script line, for example `[unknown-pin] line 12: ...` | | Planned |
| Plan: a revision token from `bp_get_graph`; an edit made from an older read is refused if the graph changed in between | | Planned |
| Plan: nested expressions in scripts, for example `br.Condition <- AND(LessEqual(Health, 0), NOT(bIsDead))` | | Planned |
| Plan: control flow statements (`if` / `else`, `for each`) that expand into Branch and loop nodes | | Planned |
| Plan: short status replies by default on every Blueprint edit tool (`bp_add_pin` and `bp_create` return the whole graph state), the full state only when asked | | Planned |
| Plan: `save=true` on edits that checks the asset out in Perforce and saves it, and names the user who holds a lock | | Planned |
| Plan: warn about a file locked by another user when the session opens, not only on save | | Planned |
| Plan: edit several Blueprints in one call, for example the same property on a few assets | | Planned |

## Reading graphs

| Issue | Workaround | Status |
|---|---|---|
| Some text from `bp_get_graph` cannot be pasted back into a script: `get=Var@Class`, `fn=self.Func`, parent calls shown as normal calls | Use `get Var member_parent=Class`, `Class.Func`, and `CallParentFunction function_name=X` for parent calls | Planned |
| Compact text hides values that equal the pin default, so `= true` or `= false` may be missing | Read with `format="json"` and `include_pin_defaults=true` | Planned |
| Reroute knots are not shown in compact text | Read with `format="json"` | Planned |
| Compact text is about twice as long as it could be: every pure node takes its own line | | Planned |
| Plan: write a pure node with a single reader inline in that reader's line, in the same nested form the script accepts | | Planned |
| Plan: read one event or function instead of the whole graph, for example `bp_get_graph(event="TakeHit")` | | Planned |
| Plan: allow reading graphs and logs while Play In Editor runs, edits stay blocked | | Planned |

## Behavior Trees

| Issue | Workaround | Status |
|---|---|---|
| Adding a service or decorator also leaves a loose copy of it floating in the tree graph | Delete the loose node in the Behavior Tree editor after the edit | Planned |

## Level sequences

| Issue | Workaround | Status |
|---|---|---|
| `level_sequence_inspect` does not show event arguments | Open the director Blueprint with `bp_get_graph` | Planned |
| Blueprint search does not look inside level sequence director Blueprints | Open the director Blueprint directly | Planned |

## Automated tests

| Issue | Workaround | Status |
|---|---|---|
| The test suite inherited from Claireon needs the separate `Untested` plugin; without it almost every test, the Blueprint editor ones included, is compiled out | Add the `Untested` plugin to the project to build them | Planned |
| Nothing added by Clarion Extended has its own tests: graph layout, compact text, the edit script, fast Blueprint search | Check changes by hand on a test Blueprint | Planned |
| Plan: plain Unreal automation tests under `ClarionExtended.*` that call the tools the same way an agent does and can be run with one `test_run` call: script edit and dry run, text read back, layout without overlaps, search, plus a regression test for every fixed item in this list | | Planned |

## Other tools

| Issue | Workaround | Status |
|---|---|---|
| `uobject_inspect` on a component of a placed actor shows every value as empty, and has no filter | Read the property directly with `get_editor_property` | Planned |
| No tool lists a Blueprint's components with inherited ones marked | Use `SubobjectDataSubsystem` from Python | Planned |
| Result layout differs between tools (for example `bp_search` with `assets_only=true` has no `text`) | Check the result keys before reading | Planned |
| No shortcut to mark a variable as SaveGame | `bp_set_variable_properties(flags=["SaveGame"])` | Planned |
| Plan: keep Python variables between `python_execute` calls of one session | | Planned |
| Plan: shorter tool schemas in `tool_search` (`bp_get_graph` is about 10 KB) | | Planned |
| Plan: show a `<hint>` only when it applies to the call that was made | | Planned |
| Plan: the same text script for Behavior Trees, State Trees and Data Assets | | Planned |

## Fab release

| Issue | Workaround | Status |
|---|---|---|
| Fab builds the plugin itself for every selected engine version and needs at least one of the three latest; only 5.7 is built now | Install from GitHub | Planned |
| Optional third-party dependencies (`BlueprintAssist`, `Untested`) are listed in the `.uplugin`; Fab should get a descriptor with engine plugins only | | Planned |
| The release archive must hold only `.uplugin`, `Source`, `Content`, `Config`, `Resources`, `LICENSE` and `README.md`, without `Binaries`, `Intermediate`, `Scripts` and other development files | | Planned |
| Fab asks to tag content made with generative AI; how this applies to AI-assisted code is to be confirmed with Fab support | | Planned |
| Before release close the most visible items above: Behavior Tree floating copies, own automated tests, a build on the next engine version | | Planned |
