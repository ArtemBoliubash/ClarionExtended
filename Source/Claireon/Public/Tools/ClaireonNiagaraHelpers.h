// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"

class UNiagaraSystem;
class UNiagaraRendererProperties;
class UNiagaraNodeOutput;
class UNiagaraNodeFunctionCall;
class UNiagaraScript;
struct FNiagaraEmitterHandle;
struct FVersionedNiagaraEmitterData;

/**
 * Helper functions for Niagara MCP tools.
 * Provides asset loading, structure formatting, class resolution, and property setting.
 */
namespace ClaireonNiagaraHelpers
{
	/** Load a UNiagaraSystem from an asset path. Returns nullptr and fills OutError on failure. */
	UNiagaraSystem* LoadNiagaraSystemAsset(const FString& AssetPath, FString& OutError);

	// ========================================================================
	// Stack Resolution + Graph Traversal
	// ========================================================================

	/** Map human-readable stack name to ENiagaraScriptUsage. Returns false if name is invalid. */
	bool ResolveStackName(const FString& StackName, ENiagaraScriptUsage& OutUsage, FString& OutError);

}
