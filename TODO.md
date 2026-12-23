# Known issues and roadmap

Problems we know about and plan to fix. If you hit one of them, the workaround column shows how to get past it today. Found something that is not listed? Open an issue.

Status: **In progress** - being worked on now, **Planned** - accepted, not started yet.

## Engine versions

| Issue | Workaround | Status |
|---|---|---|
| Only Unreal Engine 5.7 is supported for now, other versions are on hold | Use UE 5.7 | Planned |
| Plan: build on every UE 5 version from 5.0, guard engine API differences with `ENGINE_MINOR_VERSION` checks, list the tested versions in the README | | Planned |

## Text instead of JSON

The MCP transport stays JSON-RPC. Everything an agent reads and writes moves to compact text: what a tool returns can be pasted back as an edit.

| Issue | Workaround | Status |
|---|---|---|
| The Anim Blueprint script makes no blend space sample graphs and anim layers | Make them in the editor, their graphs are read and edited as text | Planned |
| The widget script has no custom resolvers of view models (MVVM) | Make them in the View Bindings window | Planned |
| The Level Sequence script makes no new parameters of material layers | Make them in Sequencer | Planned |
| The MetaSound script does not change the description of an input and edits only the default page of a graph | Make them in the editor | Planned |
| The Niagara script makes no scratch modules and custom default graphs, text with them cannot be pasted into another system | Copy the scratch modules in the editor first | Planned |

## Looking at assets and making textures

| Issue | Workaround | Status |
|---|---|---|
| The local image model (`image_generate`, `imagine(...)`) is new, its speed and memory use are not measured yet | Make the texture with patterns or import a file | In progress |

## Safety

| Issue | Workaround | Status |
|---|---|---|
| Ctrl+. and the timeout end a script between two calls, one long engine call (a large compile, a map load) runs to its end | Wait for the call to finish | Planned |
| The access token is off by default, so existing client configs keep working | Turn on "Require Token" and take the new client config from `Saved/Claireon/claude-code-mcp.json` | Planned |

## Fab release

| Issue | Workaround | Status |
|---|---|---|
| Fab builds the plugin itself for every selected engine version and needs at least one of the three latest; only 5.7 is built now | Install from GitHub | Planned |
| Fab asks to tag content made with generative AI; how this applies to AI-assisted code is to be confirmed with Fab support | | Planned |
| Before release close the most visible items above: a build on the next engine version | | Planned |
