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
| Plan, in order: Behavior Trees, Data Assets and properties, widgets, State Trees, level sequences, Material, Niagara and PCG | | Planned |

## Blueprint formatting

| Issue | Workaround | Status |
|---|---|---|
| Formatting only the edited part of a graph can leave a messy layout after several edits in a big event graph | Run `bp_format` on the whole graph, or the `Claireon.FormatGraph` console command | In progress |
| Reroute knots can be recreated with new ids by auto layout, so a knot id read earlier may no longer exist | Read the graph again after an edit before you refer to a knot | Planned |
| Data nodes can be placed on an exec row, so the exec wire runs behind them | Move them by hand or run `bp_format` on the graph | Planned |

## Behavior Trees

| Issue | Workaround | Status |
|---|---|---|
| Loose service and decorator copies left by earlier versions stay in the trees they were made in | Delete them once in the Behavior Tree editor | Planned |
| A node added next to an existing one can overlap it | Use Auto Arrange in the Behavior Tree editor | Planned |

## Automated tests

| Issue | Workaround | Status |
|---|---|---|
| The test suite inherited from Claireon needs the separate `Untested` plugin; without it almost every test, the Blueprint editor ones included, is compiled out | Add the `Untested` plugin to the project to build them | Planned |

## Other tools

| Issue | Workaround | Status |
|---|---|---|
| Result layout differs between tools (for example `bp_search` with `assets_only=true` has no `text`) | Check the result keys before reading | Planned |
| Plan: show a `<hint>` only when it applies to the call that was made | | Planned |
| Plan: the same text script for Behavior Trees, State Trees and Data Assets | | Planned |

## Fab release

| Issue | Workaround | Status |
|---|---|---|
| Fab builds the plugin itself for every selected engine version and needs at least one of the three latest; only 5.7 is built now | Install from GitHub | Planned |
| Optional third-party dependencies (`BlueprintAssist`, `Untested`) are listed in the `.uplugin`; Fab should get a descriptor with engine plugins only | | Planned |
| The release archive must hold only `.uplugin`, `Source`, `Content`, `Config`, `Resources`, `LICENSE` and `README.md`, without `Binaries`, `Intermediate`, `Scripts` and other development files | | Planned |
| Fab asks to tag content made with generative AI; how this applies to AI-assisted code is to be confirmed with Fab support | | Planned |
| Before release close the most visible items above: a build on the next engine version | | Planned |
