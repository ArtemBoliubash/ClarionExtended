# Known issues and roadmap

Problems we know about and plan to fix. If you hit one of them, the workaround column shows how to get past it today. Found something that is not listed? Open an issue.

Status: **In progress** - being worked on now, **Planned** - accepted, not started yet.

## Engine versions

| Issue | Workaround | Status |
|---|---|---|
| Only Unreal Engine 5.7 is supported for now, other versions are on hold | Use UE 5.7 | Planned |
| Plan: build on every UE 5 version from 5.0, guard engine API differences with `ENGINE_MINOR_VERSION` checks, list the tested versions in the README | | Planned |

## Text instead of JSON

The MCP transport stays JSON-RPC. Everything an agent reads and writes moves to compact text: what a tool returns can be pasted back as an edit. JSON parameters stay for internal calls, but are no longer shown to agents.

| Issue | Workaround | Status |
|---|---|---|
| About 80 tools take JSON arrays or objects (`nodes`, `connections`, `user_defined_pins`, older specs) | Use the `script` of `bp_apply_delta`, `behaviortree_apply_delta`, `widgetbp_apply_delta`, `animbp_apply_delta`, `material_apply_delta`, `statetree_apply_delta`, `level_sequence_apply_delta`, `niagara_apply_delta`, `pcg_apply_delta`, `metasound_apply_delta` and `uobject_apply_script` | Planned |
| Assets other than Blueprints, Anim Blueprints, Behavior Trees, State Trees, Level Sequences, Niagara, PCG, MetaSounds, widgets, materials, Data Assets and tables print as `name: value` lines, not as a script that can be pasted back | | Planned |
| The Anim Blueprint script makes no shared transition rules, custom blend graphs, blend space sample graphs and anim layers | Make them in the editor, their graphs are read and edited as text | Planned |
| The widget script has no events, conditions and custom resolvers of view models (MVVM) | Make them in the View Bindings window | Planned |
| The material script makes no composite nodes | Make them in the editor | Planned |
| The Level Sequence script makes no new parameters of material layers | Make them in Sequencer | Planned |
| The MetaSound script makes no comment boxes, does not change the description of an input and edits only the default page of a graph | Make them in the editor | Planned |
| The Niagara script makes no scratch modules and custom default graphs, text with them cannot be pasted into another system | Copy the scratch modules in the editor first | Planned |

## Fab release

| Issue | Workaround | Status |
|---|---|---|
| Fab builds the plugin itself for every selected engine version and needs at least one of the three latest; only 5.7 is built now | Install from GitHub | Planned |
| Fab asks to tag content made with generative AI; how this applies to AI-assisted code is to be confirmed with Fab support | | Planned |
| Before release close the most visible items above: a build on the next engine version | | Planned |
