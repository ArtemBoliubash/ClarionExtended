// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UStateTree;
class UStateTreeEditorData;
class UStateTreeState;
class UStateTreeSchema;
class UScriptStruct;
struct FStateTreeEditorNode;
struct FStateTreeTransition;
struct FStateTreeBindableStructDesc;

/**
 * Shared utility functions for State Tree MCP tools.
 * Provides asset loading, node lookup, formatting, and property manipulation.
 */
namespace ClaireonStateTreeHelpers
{
	/** Load and validate a State Tree asset from an asset path. */
	UStateTree* LoadStateTreeAsset(const FString& AssetPath, FString& OutError);

	/** Get the editor data from a State Tree asset. */
	UStateTreeEditorData* GetEditorData(UStateTree* StateTree, FString& OutError);

	/** Recursively search for a state by GUID through SubTrees/Children. */
	UStateTreeState* FindStateById(UStateTreeEditorData* EditorData, const FGuid& StateId);

	/** Format a single state and its immediate children. */
	FString FormatStateArea(UStateTreeState* State);

	/** Format a single editor node (type name + key property values). */
	FString FormatEditorNode(const FStateTreeEditorNode& Node);

	/** Resolve a struct name string to a UScriptStruct*. */
	UScriptStruct* ResolveNodeStruct(const FString& StructName, FString& OutError);

	/** Set a property value on a node via ImportText. */
	bool SetNodeProperty(FStateTreeEditorNode& Node, const FString& PropertyName, const FString& PropertyValue, bool bOnInstanceData, FString& OutError);

	/**
	 * Walks a dot-path on a UStruct, returning the leaf FProperty + the address inside StructPtr.
	 * Returns false and sets OutError if any segment is unresolvable.
	 *
	 * Owned by F1. F2 and F4 depend on this signature only -- they do NOT redeclare or fork it.
	 */
	bool ResolvePropertyPath(
		const UStruct* RootStruct,
		void* StructPtr,
		const FString& PropertyPath,
		FProperty*& OutLeafProperty,
		void*& OutLeafAddress,
		FString& OutError);

	/**
	 * Emits a single FStateTreeBindableStructDesc as a JSON record (name, guid, struct, source_type, state_path).
	 *
	 * Owned by F3. F5 (list_binding_sources) consumes this signature only -- it does NOT redeclare or fork it.
	 */
	TSharedPtr<FJsonObject> EmitBindingSourceRecord(const FStateTreeBindableStructDesc& Desc);

} // namespace ClaireonStateTreeHelpers
