// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

/** The node types a Blueprint script can make, bp_list_node_types shows them */
namespace ClaireonBlueprintNodeTypes
{
	/** How this node_type is built. */
	enum class ENodeTypeKind : uint8
	{
		/** Routed to ClaireonBlueprintNodeFactory::CreateNode. */
		Factory,

		/** Rewritten to a MacroInstance of an engine StandardMacros entry. */
		Shorthand,

		/** The Generic + class_name escape hatch. */
		Generic
	};

	struct FNodeTypeInfo
	{
		/** The node_type string callers pass. */
		const TCHAR* Alias = nullptr;

		ENodeTypeKind Kind = ENodeTypeKind::Factory;

		/** Params it is not made without. */
		TArray<FString> RequiredParams;

		/** Params that change the result but are not required. */
		TArray<FString> OptionalParams;

		const TCHAR* Description = nullptr;
	};

	/** The full table, one entry per dispatchable node_type. */
	CLAIREON_API const TArray<FNodeTypeInfo>& GetRegistry();

	/** True when this node_type is a shorthand for an engine StandardMacros macro. */
	CLAIREON_API bool IsMacroShorthand(const FString& NodeType);

	/** Every Shorthand-kind alias, for the macro-shorthand rewrite. */
	CLAIREON_API const TArray<FString>& GetMacroShorthandNames();
}
