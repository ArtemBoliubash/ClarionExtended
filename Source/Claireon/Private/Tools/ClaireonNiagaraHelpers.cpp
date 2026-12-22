// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonNiagaraHelpers.h"
#include "ClaireonNameResolver.h"
#include "ClaireonPathResolver.h"
#include "ClaireonLog.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitter.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraLightRendererProperties.h"
#include "NiagaraTypes.h"
#include "NiagaraGraph.h"
#include "NiagaraNode.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScript.h"
#include "NiagaraParameterMapHistory.h"
#include "EdGraphSchema_Niagara.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "AssetRegistry/AssetRegistryModule.h"

// ============================================================================
// File-local helpers for graph traversal (replacing non-exported engine functions)
// ============================================================================

namespace ClaireonNiagaraHelpersInternal
{

/** Find the ParameterMap input pin on a Niagara node by checking pin types. */
UEdGraphPin* FindParameterMapInputPin(UNiagaraNode& Node)
{
	FPinCollectorArray InputPins;
	Node.GetInputPins(InputPins);
	for (UEdGraphPin* Pin : InputPins)
	{
		FNiagaraTypeDefinition PinType = UEdGraphSchema_Niagara::PinToTypeDefinition(Pin);
		if (PinType == FNiagaraTypeDefinition::GetParameterMapDef())
		{
			return Pin;
		}
	}
	return nullptr;
}

/** Find the ParameterMap output pin on a Niagara node by checking pin types. */
UEdGraphPin* FindParameterMapOutputPin(UNiagaraNode& Node)
{
	FPinCollectorArray OutputPins;
	Node.GetOutputPins(OutputPins);
	for (UEdGraphPin* Pin : OutputPins)
	{
		FNiagaraTypeDefinition PinType = UEdGraphSchema_Niagara::PinToTypeDefinition(Pin);
		if (PinType == FNiagaraTypeDefinition::GetParameterMapDef())
		{
			return Pin;
		}
	}
	return nullptr;
}

/**
 * Local reimplementation of FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin
 * which is not exported from NiagaraEditor. Finds an existing override pin for a module input.
 */
UEdGraphPin* FindStackFunctionInputOverridePin(UNiagaraNodeFunctionCall& StackFunctionCall, FNiagaraParameterHandle AliasedInputParameterHandle)
{
	// Find the ParameterMapSet node connected to the function call's parameter map input
	UEdGraphPin* FuncInputPin = FindParameterMapInputPin(StackFunctionCall);
	if (FuncInputPin && FuncInputPin->LinkedTo.Num() == 1)
	{
		UEdGraphNode* OverrideNode = FuncInputPin->LinkedTo[0]->GetOwningNode();
		if (IsValid(OverrideNode))
		{
			// Search the override node's input pins for one matching the aliased handle name
			for (UEdGraphPin* Pin : OverrideNode->Pins)
			{
				if (Pin->Direction == EGPD_Input && Pin->PinName == AliasedInputParameterHandle.GetParameterHandleString())
				{
					return Pin;
				}
			}
		}
	}
	return nullptr;
}

}  // namespace ClaireonNiagaraHelpersInternal

// ============================================================================
// Asset Loading
// ============================================================================

UNiagaraSystem* ClaireonNiagaraHelpers::LoadNiagaraSystemAsset(const FString& AssetPath, FString& OutError)
{
	auto ResolveResult = ClaireonPathResolver::Resolve(AssetPath);
	if (!ResolveResult.bSuccess)
	{
		OutError = ResolveResult.Error;
		return nullptr;
	}
	const FString ResolvedPath = ResolveResult.ResolvedPath.Path;

	FSoftObjectPath SoftPath(ResolvedPath);
	UObject* LoadedObj = SoftPath.TryLoad();
	if (!IsValid(LoadedObj))
	{
		OutError = FString::Printf(TEXT("Failed to load asset at path: %s"), *ResolvedPath);
		return nullptr;
	}

	UNiagaraSystem* System = Cast<UNiagaraSystem>(LoadedObj);
	if (!IsValid(System))
	{
		OutError = FString::Printf(TEXT("Asset at %s is not a Niagara System (actual type: %s)"), *ResolvedPath, *LoadedObj->GetClass()->GetName());
		return nullptr;
	}

	return System;
}

// ============================================================================
// Formatting Helpers
// ============================================================================

// ============================================================================
// Property Setting
// ============================================================================

// ============================================================================
// Stack Resolution + Graph Traversal
// ============================================================================

bool ClaireonNiagaraHelpers::ResolveStackName(const FString& StackName, ENiagaraScriptUsage& OutUsage, FString& OutError)
{
	if (StackName.Equals(TEXT("EmitterSpawn"), ESearchCase::IgnoreCase))
	{
		OutUsage = ENiagaraScriptUsage::EmitterSpawnScript;
		return true;
	}
	if (StackName.Equals(TEXT("EmitterUpdate"), ESearchCase::IgnoreCase))
	{
		OutUsage = ENiagaraScriptUsage::EmitterUpdateScript;
		return true;
	}
	if (StackName.Equals(TEXT("ParticleSpawn"), ESearchCase::IgnoreCase))
	{
		OutUsage = ENiagaraScriptUsage::ParticleSpawnScript;
		return true;
	}
	if (StackName.Equals(TEXT("ParticleUpdate"), ESearchCase::IgnoreCase))
	{
		OutUsage = ENiagaraScriptUsage::ParticleUpdateScript;
		return true;
	}
	if (StackName.Equals(TEXT("ParticleEvent"), ESearchCase::IgnoreCase))
	{
		OutUsage = ENiagaraScriptUsage::ParticleEventScript;
		return true;
	}

	OutError = TEXT("Invalid stack name. Valid: EmitterSpawn, EmitterUpdate, ParticleSpawn, ParticleUpdate, ParticleEvent");
	return false;
}

// ============================================================================
// User Parameter helpers
// ============================================================================

