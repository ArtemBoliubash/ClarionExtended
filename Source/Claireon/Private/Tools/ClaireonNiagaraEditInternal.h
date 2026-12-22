// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT
//
// File-local helpers shared across the decomposed Niagara edit tools.
// Reimplementations of non-exported Niagara editor utilities (UE 5.5).

#pragma once

#include "CoreMinimal.h"
#include "NiagaraNode.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeInput.h"
#include "NiagaraScriptSource.h"
#include "NiagaraGraph.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraParameterMapHistory.h"
#include "EdGraphSchema_Niagara.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"

namespace ClaireonNiagaraEditInternal
{
	/** Find the ParameterMap input pin on a Niagara node by checking pin types. */
	inline UEdGraphPin* FindParameterMapInputPin(UNiagaraNode& Node)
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
	inline UEdGraphPin* FindParameterMapOutputPin(UNiagaraNode& Node)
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
	 * Local reimplementation of FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin.
	 * Finds an existing override pin for a module input (read-only lookup).
	 */
	inline UEdGraphPin* FindStackFunctionInputOverridePin(UNiagaraNodeFunctionCall& StackFunctionCall, FNiagaraParameterHandle AliasedInputParameterHandle)
	{
		UEdGraphPin* FuncInputPin = ClaireonNiagaraEditInternal::FindParameterMapInputPin(StackFunctionCall);
		if (FuncInputPin && FuncInputPin->LinkedTo.Num() == 1)
		{
			UEdGraphNode* OverrideNode = FuncInputPin->LinkedTo[0]->GetOwningNode();
			if (OverrideNode)
			{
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

	/**
	 * Ensures a Niagara graph has a valid Input -> Output parameter map chain for the given usage.
	 * Creates an input node and wires it to the output node if the chain is broken.
	 */
	inline void EnsureGraphInputOutputChain(UNiagaraGraph* Graph, ENiagaraScriptUsage Usage, FGuid UsageId)
	{
		if (!Graph)
		{
			return;
		}

		UNiagaraNodeOutput* OutputNode = Graph->FindEquivalentOutputNode(Usage, UsageId);
		if (!OutputNode)
		{
			return;
		}

		UEdGraphPin* OutputInputPin = ClaireonNiagaraEditInternal::FindParameterMapInputPin(*OutputNode);
		if (!OutputInputPin)
		{
			return;
		}

		UNiagaraNode* CurrentNode = OutputNode;
		bool bFoundInputNode = false;
		while (CurrentNode)
		{
			UEdGraphPin* InputPin = ClaireonNiagaraEditInternal::FindParameterMapInputPin(*CurrentNode);
			if (InputPin && InputPin->LinkedTo.Num() == 1)
			{
				UNiagaraNode* PrevNode = Cast<UNiagaraNode>(InputPin->LinkedTo[0]->GetOwningNode());
				if (Cast<UNiagaraNodeInput>(PrevNode))
				{
					bFoundInputNode = true;
					break;
				}
				CurrentNode = PrevNode;
			}
			else
			{
				break;
			}
		}

		if (bFoundInputNode)
		{
			return;
		}

		Graph->Modify();

		FGraphNodeCreator<UNiagaraNodeInput> InputNodeCreator(*Graph);
		UNiagaraNodeInput* InputNode = InputNodeCreator.CreateNode();
		InputNode->Input = FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("InputMap"));
		InputNode->Usage = ENiagaraInputNodeUsage::Parameter;
		InputNodeCreator.Finalize();

		UEdGraphPin* InputNodeOutputPin = ClaireonNiagaraEditInternal::FindParameterMapOutputPin(*InputNode);
		if (InputNodeOutputPin && OutputInputPin)
		{
			OutputInputPin->BreakAllPinLinks();
			OutputInputPin->MakeLinkTo(InputNodeOutputPin);
		}
	}

	/** Validate all emitter stack graphs for a newly added emitter. */
	inline void EnsureEmitterGraphChains(UNiagaraSystem* System, int32 EmitterIndex)
	{
		if (!System)
		{
			return;
		}

		const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
		if (EmitterIndex < 0 || EmitterIndex >= Handles.Num())
		{
			return;
		}

		FVersionedNiagaraEmitterData* EmitterData = Handles[EmitterIndex].GetEmitterData();
		if (!EmitterData)
		{
			return;
		}

		UNiagaraScriptSource* ScriptSource = Cast<UNiagaraScriptSource>(EmitterData->GraphSource);
		if (!ScriptSource || !ScriptSource->NodeGraph)
		{
			return;
		}

		UNiagaraGraph* Graph = ScriptSource->NodeGraph;

		EnsureGraphInputOutputChain(Graph, ENiagaraScriptUsage::EmitterSpawnScript, EmitterData->EmitterSpawnScriptProps.Script->GetUsageId());
		EnsureGraphInputOutputChain(Graph, ENiagaraScriptUsage::EmitterUpdateScript, EmitterData->EmitterUpdateScriptProps.Script->GetUsageId());
		EnsureGraphInputOutputChain(Graph, ENiagaraScriptUsage::ParticleSpawnScript, EmitterData->SpawnScriptProps.Script->GetUsageId());
		EnsureGraphInputOutputChain(Graph, ENiagaraScriptUsage::ParticleUpdateScript, EmitterData->UpdateScriptProps.Script->GetUsageId());
	}
}
