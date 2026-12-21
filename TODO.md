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
| About 80 tools take JSON arrays or objects (`nodes`, `connections`, `user_defined_pins`, State Tree, Niagara, PCG, Material and sequence specs) | Use the `script` of `bp_apply_delta`, `behaviortree_apply_delta`, `widgetbp_apply_delta` and `uobject_apply_script` | Planned |
| Assets other than Blueprints, Behavior Trees, widgets and Data Assets are read as JSON | | Planned |
| Plan: one text grammar for every graph: the Blueprint line format (`id Title fn=...`, `pin <- src`, `then -> dst`) for Material, Niagara, PCG and Anim graphs, indented trees for State Trees | | Planned |
| Plan: every tool returns short text and keeps structured data for Python only; `tool_search` shows a short signature and a script example instead of the JSON schema | | Planned |
| The widget script has no bindings and animations | Use the `widgetbp_*` binding and animation tools | Planned |
| Plan, in order: State Trees, level sequences, Material, Niagara and PCG | | Planned |

## Automated tests

| Issue | Workaround | Status |
|---|---|---|
| The test suite inherited from Claireon needs the separate `Untested` plugin; without it almost every test, the Blueprint editor ones included, is compiled out | Add the `Untested` plugin to the project to build them | Planned |

## Other tools

| Issue | Workaround | Status |
|---|---|---|
| Result keys differ between tools: some return `text`, others only structured data | Check the result keys before reading | Planned |
| Plan: show a `<hint>` only when it applies to the call that was made | | In progress |
| Plan: the same text script for State Trees | | Planned |

## Fab release

| Issue | Workaround | Status |
|---|---|---|
| Fab builds the plugin itself for every selected engine version and needs at least one of the three latest; only 5.7 is built now | Install from GitHub | Planned |
| Optional third-party dependencies (`BlueprintAssist`, `Untested`) are listed in the `.uplugin`; Fab should get a descriptor with engine plugins only | | Planned |
| The release archive must hold only `.uplugin`, `Source`, `Content`, `Config`, `Resources`, `LICENSE` and `README.md`, without `Binaries`, `Intermediate`, `Scripts` and other development files | | Planned |
| Fab asks to tag content made with generative AI; how this applies to AI-assisted code is to be confirmed with Fab support | | Planned |
| Before release close the most visible items above: a build on the next engine version | | Planned |
