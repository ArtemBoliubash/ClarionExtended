// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"
#include "Tools/ClaireonBlueprintGraphEditToolBase.h"

/**
 * Atomic batch Blueprint graph editor — K2 counterpart to animbp_apply_delta.
 *
 * Shape mirrors the anim batch tool: a single call disconnects links, removes nodes,
 * creates new nodes (referenced by local IDs within the same call), and connects pins,
 * all inside one FScopedTransaction.
 *
 * Session-based: requires an existing session opened via bp_open or bp_create.
 * Sessions are shared across the bp_* tools.
 *
 * Node-type surface matches the factory (ClaireonBlueprintNodeFactory) — CallFunction,
 * VariableGet/Set, Branch/Sequence/Cast/CustomEvent/Knot/Comment, Select, MakeArray/Set/Map,
 * GetArrayItem, MakeStruct/BreakStruct, Switch{Integer/String/Name/Enum},
 * ForEachElementInEnum, DoOnceMultiInput, Macro + named aliases, and Generic with class_name.
 * Rare types (Timeline, Delegate variants, EventOverride) are handled by the incremental
 * bp_add_node tool until the factory's typed dispatch is extended.
 */
// Inherits the shared bp session base (rather than IClaireonTool directly) so
// Execute can use BeginSessionOp: that is what makes the long-advertised
// asset_path auto-open real, and it brings the nested-params unwrap and
// response_mode handling every sibling bp_* tool already has. GetCategory /
// RequiresNoPIE come from the base with the same values this tool declared.
class CLAIREON_API ClaireonTool_ApplyBlueprintDelta : public ClaireonBlueprintGraphEditToolBase
{
public:
	FString GetOperation() const override;
	FString GetDescription() const override;
	TSharedPtr<FJsonObject> GetInputSchema() const override;
	FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	/** Puts a stable code in front of an error, as in [unknown-pin] */
	static FString WithCode(const FString& Message);

	/** The caller has a transaction open and undoes all of it when a call fails */
	bool bCallerUndoes = false;

private:
	/** Edits one graph of one Blueprint */
	FToolResult ApplyOne(const TSharedPtr<FJsonObject>& Arguments);
	/** Runs a script with 'asset' lines. Every asset is checked first, so a mistake in one leaves all as they were */
	FToolResult ApplyMany(const TSharedPtr<FJsonObject>& Arguments, const FString& Script);
	/** Appends the edits of a text script to the op arrays of Ops. The variables and functions are read first and on their own, without a graph */
	static bool ParseScript(const FString& Script, const UBlueprint* Blueprint, const UEdGraph* Graph, FJsonObject& Ops, FString& OutError);
	/** Splits "node.pin" into its parts, Pin gets DefaultPin when the text names no pin */
	static void ParseEndpoint(const FString& Text, const TCHAR* DefaultPin, FString& OutNode, FString& OutPin);
	/** Whitespace separated tokens, quoted strings and bracketed JSON stay whole */
	static TArray<FString> Tokenize(const FString& Text);
	static int32 FindOutsideQuotes(const FString& Text, const TCHAR* Needle);
	static FString Unquote(const FString& Text);
};
