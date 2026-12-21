# TODO

Rough edges found while using Clarion Extended on real Blueprint work. Remove an item once it is fixed.

## Script (`bp_apply_delta`)

- [ ] **ListenForGameplayMessages is not supported.** A plain name gives "Unsupported node_type", `Generic class_name=K2Node_AsyncAction_ListenForGameplayMessages` fails with "proxy fields not populated", extra `key=value` pairs are not passed as node properties, and `AsyncAction function_name=...` creates a plain `K2Node_AsyncAction`. It only works through `bp_add_node(node_type="Generic", ..., node_properties={ProxyFactoryFunctionName, ProxyFactoryClass, ProxyClass})` and wiring by guid. Add a `listen Channel=... PayloadType=...` form or fill the proxy fields for this class automatically.
- [ ] **`Delay` is not a node type.** `KismetSystemLibrary.Delay` works. Map common latent names (Delay, RetriggerableDelay) the same way as Branch and Sequence.
- [ ] **Pin defaults are applied before connections.** A wildcard pin (for example `B` on an enum equality) has no type yet, so `eq.B = Value` is rejected and needs a second call after wiring.
- [ ] **Calling a function of the edited Blueprint** needs `BP_X_C.Func`. A bare `Func` is read as a node type, and `f Func` / `call Func` from the hint fail.
- [ ] **prefer_local_gets leaves an orphan.** The get declared in the script stays in the graph unconnected, and the warning names a wrong pin (for example "sourced lv.then" for a pure getter). Delete the get the tool replaced itself; cleaning up by "unconnected pure get" also removes getters that were in the graph before.
- [ ] **Misleading class warning.** `TimeManagementLibrary.Conv_QualifiedFrameTimeToSeconds` warns "Class not found ... node will be created with empty pins" but then creates a correct `TimeManagementBlueprintLibrary` node.
- [ ] **New variables default to EditAnywhere** (`var X float`). Script variables should be private unless asked.
- [ ] **`real` is not a variable type keyword**; only `float` works.

## Text that does not paste back

- [ ] `bp_get_graph` writes `get=Var@Class`, the script rejects that form and needs `get Var member_parent=Class`.
- [ ] `fn=self.K2_SetActorLocation` is read as class `self` (Class not found).
- [ ] `fn=BP_X_C.ReceiveBeginPlay` for a parent call creates a plain call (recursion risk). It needs `CallParentFunction function_name=X`, which the script hint does not mention.
- [ ] Display names are not resolved, for example `GetActorTransform` to `Actor.GetTransform`.

## Reading graphs

- [ ] **Compact text hides literals equal to the pin default**, for example `IsInWater = true` on a call whose parameter defaults to true, `ReturnValue = true` on a Return Node, `X = false` on a Set node. It reads as "no value". JSON with `include_pin_defaults=true` shows them.
- [ ] **Reroute knots are invisible in compact text** (wires are shown straight through them), and auto layout may recreate knots with new guids, so a knot guid read a minute ago is gone. Show knots, or let scripts target "the wire into X.pin" instead of the knot.
- [ ] **Level sequence events are opaque.** `level_sequence_inspect` shows event endpoints but not their payload arguments. The director Blueprint is reachable only via `unreal.find_object(None, "<seq path>.<name>:<name>_DirectorBP")`, and `bp_search` does not index director graphs.

## Layout

- [ ] **Scoped formatting gives bad results.** The auto layout that `bp_apply_delta` runs on only the nodes it changed produces messy graphs after a few edits in an existing event graph (new branch, Tick block, removed call). Needs repro screenshots.

## Other tools

- [ ] **Inconsistent result shapes.** `bp_search` with `assets_only=true` has no `data.text`, `bp_get_graph` text lives in `data.graphs[i].text`.
- [ ] **`uobject_inspect` on a component of a placed level actor** lists every property value as `None`, while `get_editor_property` returns real values. It also has no property filter, so a quick check returns 100+ entries.
- [ ] **No tool lists a Blueprint component hierarchy** with an inherited flag; it needs `SubobjectDataSubsystem` by hand.
- [ ] **`bp_set_variable_properties` has no SaveGame shortcut**; `flags=["SaveGame"]` works.
