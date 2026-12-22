# Known issues and roadmap

Problems we know about and plan to fix. If you hit one of them, the workaround column shows how to get past it today. Found something that is not listed? Open an issue.

Status: **In progress** - being worked on now, **Planned** - accepted, not started yet.

## Engine versions

| Issue | Workaround | Status |
|---|---|---|
| Daily work is on Unreal Engine 5.7. The plugin also compiles on 5.9; 5.8 and versions before 5.7 are not built | Use UE 5.7 | In progress |
| Plan: build on every UE 5 version from 5.0, guard engine API differences with `ENGINE_MINOR_VERSION` checks, list the tested versions in the README | | Planned |

## Text instead of JSON

The MCP transport stays JSON-RPC. Everything an agent reads and writes moves to compact text: what a tool returns can be pasted back as an edit. JSON parameters stay for the inherited tests and internal calls, but are no longer shown to agents.

| Issue | Workaround | Status |
|---|---|---|
| About 80 tools take JSON arrays or objects (`nodes`, `connections`, `user_defined_pins`, Niagara and PCG specs) | Use the `script` of `bp_apply_delta`, `behaviortree_apply_delta`, `widgetbp_apply_delta`, `material_apply_delta`, `statetree_apply_delta`, `level_sequence_apply_delta` and `uobject_apply_script` | Planned |
| Assets other than Blueprints, Behavior Trees, State Trees, Level Sequences, widgets, materials and Data Assets are read as JSON | | Planned |
| Plan: the text form of materials (`Class #id`, `Input <- #id`) for Niagara, PCG and Anim graphs | | Planned |
| Plan: every tool returns short text and keeps structured data for Python only; `tool_search` shows a short signature and a script example instead of the JSON schema | | Planned |
| The widget script has no bindings and animations | Use the `widgetbp_*` binding and animation tools | Planned |
| The material script makes no comment boxes and does not reach material layers and composite nodes | Make them in the editor | Planned |
| The State Tree script makes no property functions and output bindings | Use the `statetree_*` tools or the editor | Planned |
| The Level Sequence script has no folders, marked frames and new parameters of material tracks | Make them in Sequencer | Planned |
| Plan, in order: Niagara and PCG | | Planned |

## Automated tests

| Issue | Workaround | Status |
|---|---|---|
| The test suite inherited from Claireon needs the separate `Untested` plugin; without it almost every test, the Blueprint editor ones included, is compiled out | Add the `Untested` plugin to the project to build them | Planned |

## Other tools

| Issue | Workaround | Status |
|---|---|---|
| Result keys differ between tools: some return `text`, others only structured data | Check the result keys before reading | Planned |

## Fab release

| Issue | Workaround | Status |
|---|---|---|
| Fab builds the plugin itself for every selected engine version and needs at least one of the three latest; 5.7 and 5.9 are built now | Install from GitHub | Planned |
| Fab asks to tag content made with generative AI; how this applies to AI-assisted code is to be confirmed with Fab support | | Planned |
| Before release close the most visible items above: a build on the next engine version | | Planned |
