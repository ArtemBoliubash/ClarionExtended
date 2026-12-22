// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonNiagaraScript.h"
#include "Tools/ClaireonNiagaraEditInternal.h"
#include "Tools/ClaireonNiagaraHelpers.h"
#include "Tools/ClaireonPropertyText.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Curves/RichCurve.h"
#include "Misc/StringOutputDevice.h"
#include "EdGraph/EdGraph.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraDataInterfaceCurveBase.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraParameterBinding.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraScript.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraTypeRegistry.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "UObject/StructOnScope.h"
#include "UObject/UObjectIterator.h"
#include "UpgradeNiagaraScriptResults.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

using namespace ClaireonNiagaraEditInternal;

static const TPair<const TCHAR*, ENiagaraScriptUsage> StackNames[] = {
	{ TEXT("SystemSpawn"), ENiagaraScriptUsage::SystemSpawnScript },
	{ TEXT("SystemUpdate"), ENiagaraScriptUsage::SystemUpdateScript },
	{ TEXT("EmitterSpawn"), ENiagaraScriptUsage::EmitterSpawnScript },
	{ TEXT("EmitterUpdate"), ENiagaraScriptUsage::EmitterUpdateScript },
	{ TEXT("ParticleSpawn"), ENiagaraScriptUsage::ParticleSpawnScript },
	{ TEXT("ParticleUpdate"), ENiagaraScriptUsage::ParticleUpdateScript }
};

FClaireonNiagaraScript::FClaireonNiagaraScript(UNiagaraSystem* InSystem)
	: System(InSystem)
{
}

UNiagaraSystem* FClaireonNiagaraScript::MakeCopy(const UNiagaraSystem* Original)
{
	UPackage* Package = CreatePackage(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/ClarionNiagaraCheck")).ToString());
	Package->SetFlags(RF_Transient);
	UNiagaraSystem* Copy = DuplicateObject<UNiagaraSystem>(Original, Package);
	// The copy never compiles, a compile in the background would outlive it
	Package->SetPackageFlags(PKG_FilterEditorOnly);
	// A copied node has a new id, the script names the old ones
	const auto SameIds = [](const UNiagaraScriptSourceBase* From, UNiagaraScriptSourceBase* To)
	{
		const UNiagaraGraph* FromGraph = From ? CastChecked<UNiagaraScriptSource>(From)->NodeGraph.Get() : nullptr;
		UNiagaraGraph* ToGraph = To ? CastChecked<UNiagaraScriptSource>(To)->NodeGraph.Get() : nullptr;
		for (int32 Index = 0; FromGraph && ToGraph && FromGraph->Nodes.Num() == ToGraph->Nodes.Num() && Index < FromGraph->Nodes.Num(); ++Index)
		{
			if (FromGraph->Nodes[Index] && ToGraph->Nodes[Index])
			{
				ToGraph->Nodes[Index]->NodeGuid = FromGraph->Nodes[Index]->NodeGuid;
			}
		}
	};
	SameIds(Original->GetSystemSpawnScript()->GetLatestSource(), Copy->GetSystemSpawnScript()->GetLatestSource());
	for (int32 Index = 0; Index < Original->GetEmitterHandles().Num(); ++Index)
	{
		const FVersionedNiagaraEmitterData* From = Original->GetEmitterHandles()[Index].GetEmitterData();
		const FVersionedNiagaraEmitterData* To = Copy->GetEmitterHandles()[Index].GetEmitterData();
		if (From && To)
		{
			SameIds(From->GraphSource, To->GraphSource);
		}
	}
	return Copy;
}

FString FClaireonNiagaraScript::FInput::Name() const
{
	FString Text = Variable.GetName().ToString();
	Text.RemoveFromStart(TEXT("Module."));
	return Text;
}

const TArray<FClaireonNiagaraScript::FPlace>& FClaireonNiagaraScript::All() const
{
	if (!bStale)
	{
		return Places;
	}
	bStale = false;
	Places.Reset();
	const auto AddStack = [this](const FGuid& Emitter, ENiagaraScriptUsage Usage)
	{
		FPlace Stack;
		Stack.Kind = EKind::Stack;
		Stack.Emitter = Emitter;
		Stack.Usage = Usage;
		AddCalls(Stack, Places);
	};
	AddStack(FGuid(), ENiagaraScriptUsage::SystemSpawnScript);
	AddStack(FGuid(), ENiagaraScriptUsage::SystemUpdateScript);
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		FPlace Emitter;
		Emitter.Kind = EKind::Emitter;
		Emitter.Id = Handle.GetId();
		Emitter.Emitter = Handle.GetId();
		Emitter.Object = StatelessOf(Handle);
		Places.Add(Emitter);
		const FVersionedNiagaraEmitterData* Data = Emitter.Object ? nullptr : Handle.GetEmitterData();
		if (!Data)
		{
			continue;
		}
		AddStack(Handle.GetId(), ENiagaraScriptUsage::EmitterSpawnScript);
		AddStack(Handle.GetId(), ENiagaraScriptUsage::EmitterUpdateScript);
		AddStack(Handle.GetId(), ENiagaraScriptUsage::ParticleSpawnScript);
		AddStack(Handle.GetId(), ENiagaraScriptUsage::ParticleUpdateScript);
		for (const FNiagaraEventScriptProperties& Event : Data->GetEventHandlers())
		{
			FPlace Place = Emitter;
			Place.Kind = EKind::Event;
			Place.Usage = ENiagaraScriptUsage::ParticleEventScript;
			Place.UsageId = Event.Script ? Event.Script->GetUsageId() : FGuid();
			Place.Id = Place.UsageId;
			Places.Add(Place);
			AddCalls(Place, Places);
		}
		for (UNiagaraSimulationStageBase* Stage : Data->GetSimulationStages())
		{
			FPlace Place = Emitter;
			Place.Kind = EKind::Stage;
			Place.Usage = ENiagaraScriptUsage::ParticleSimulationStageScript;
			Place.UsageId = Stage && Stage->Script ? Stage->Script->GetUsageId() : FGuid();
			Place.Id = Place.UsageId;
			Place.Object = Stage;
			Places.Add(Place);
			AddCalls(Place, Places);
		}
		for (UNiagaraRendererProperties* Renderer : Data->GetRenderers())
		{
			FPlace Place = Emitter;
			Place.Kind = EKind::Renderer;
			Place.Id = Renderer->GetMergeId();
			Place.Object = Renderer;
			Places.Add(Place);
		}
	}
	return Places;
}

void FClaireonNiagaraScript::AddCalls(const FPlace& Stack, TArray<FPlace>& Out) const
{
	for (UNiagaraNodeFunctionCall* Call : CallsOf(Stack))
	{
		FPlace Place = Stack;
		Place.Kind = EKind::Call;
		Place.Id = Call->NodeGuid;
		Place.Call = Call;
		Place.Object = nullptr;
		Out.Add(Place);
		AddNested(Place, Out);
	}
}

void FClaireonNiagaraScript::AddNested(const FPlace& Call, TArray<FPlace>& Out) const
{
	const UNiagaraNode* Override = OverrideNode(Call.Call);
	if (!Override)
	{
		return;
	}
	const FString Prefix = Call.Call->GetFunctionName() + TEXT(".");
	for (const UEdGraphPin* Pin : Override->Pins)
	{
		if (Pin->Direction != EGPD_Input || Pin->LinkedTo.Num() != 1 || !Pin->PinName.ToString().StartsWith(Prefix))
		{
			continue;
		}
		if (UNiagaraNodeFunctionCall* Dynamic = Cast<UNiagaraNodeFunctionCall>(Pin->LinkedTo[0]->GetOwningNode()))
		{
			FPlace Place = Call;
			Place.Id = Dynamic->NodeGuid;
			Place.Call = Dynamic;
			Place.bDynamic = true;
			Out.Add(Place);
			AddNested(Place, Out);
		}
	}
}

FString FClaireonNiagaraScript::ShortId(const FPlace& Place) const
{
	const FString Full = Place.Id.ToString(EGuidFormats::DigitsLower);
	int32 Length = 4;
	bool bTwice = false;
	for (const FPlace& Other : All())
	{
		// Emitters made from one template have nodes with the same ids
		bTwice |= Other.Id == Place.Id && Other.Emitter != Place.Emitter;
		while (Other.Id != Place.Id && Length < 32 && Other.Id.ToString(EGuidFormats::DigitsLower).StartsWith(Full.Left(Length)))
		{
			++Length;
		}
	}
	FString Prefix;
	if (bTwice && Place.Kind != EKind::Emitter)
	{
		FPlace Emitter;
		Emitter.Kind = EKind::Emitter;
		Emitter.Id = Place.Emitter;
		Emitter.Emitter = Place.Emitter;
		Prefix = ShortId(Emitter) + TEXT(".");
	}
	return Prefix + Full.Left(Length);
}

bool FClaireonNiagaraScript::FindId(const FString& Text, const FPlace* Near, FPlace& Out, FString& OutError) const
{
	if (const FPlace* Named = Names.Find(Text))
	{
		Out = *Named;
		return true;
	}
	FString EmitterText;
	FString Digits = Text;
	Text.Split(TEXT("."), &EmitterText, &Digits);
	Digits = Digits.Replace(TEXT("-"), TEXT("")).ToLower();
	TArray<FPlace> ById;
	TArray<FPlace> ByName;
	for (const FPlace& Place : All())
	{
		const FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
		const bool bHere = EmitterText.IsEmpty() || (Handle && (Place.Emitter.ToString(EGuidFormats::DigitsLower).StartsWith(EmitterText.ToLower()) || Handle->GetName().ToString().Equals(EmitterText, ESearchCase::IgnoreCase)));
		if (bHere && Digits.Len() >= 4 && Place.Id.ToString(EGuidFormats::DigitsLower).StartsWith(Digits))
		{
			ById.Add(Place);
		}
		const FString Name = Place.Kind == EKind::Emitter && Handle ? Handle->GetName().ToString() : Place.Call ? Place.Call->GetFunctionName() : FString();
		if (bHere && Name.Equals(EmitterText.IsEmpty() ? Text : Text.Mid(EmitterText.Len() + 1), ESearchCase::IgnoreCase))
		{
			ByName.Add(Place);
		}
	}
	TArray<FPlace>& Found = ById.Num() > 0 ? ById : ByName;
	if (Found.Num() > 1 && Near && Near->Emitter.IsValid())
	{
		Found.RemoveAll([Near](const FPlace& Place) { return Place.Emitter != Near->Emitter; });
	}
	if (Found.Num() != 1)
	{
		OutError = FString::Printf(TEXT("node '#%s' %s"), *Text, Found.Num() == 0 ? TEXT("not found") : TEXT("is not the only one, write '#emitter.id'"));
		return false;
	}
	Out = Found[0];
	return true;
}

FNiagaraEmitterHandle* FClaireonNiagaraScript::HandleOf(const FGuid& Emitter) const
{
	return System->GetEmitterHandles().FindByPredicate([&](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == Emitter; });
}

FVersionedNiagaraEmitterData* FClaireonNiagaraScript::DataOf(const FGuid& Emitter) const
{
	const FNiagaraEmitterHandle* Handle = HandleOf(Emitter);
	return Handle ? Handle->GetEmitterData() : nullptr;
}

UObject* FClaireonNiagaraScript::StatelessOf(const FNiagaraEmitterHandle& Handle)
{
	if (Handle.GetEmitterMode() != ENiagaraEmitterMode::Stateless)
	{
		return nullptr;
	}
	const FObjectProperty* Property = CastField<FObjectProperty>(FNiagaraEmitterHandle::StaticStruct()->FindPropertyByName(TEXT("StatelessEmitter")));
	return Property ? Property->GetObjectPropertyValue_InContainer(&Handle) : nullptr;
}

FNiagaraEventScriptProperties* FClaireonNiagaraScript::EventOf(const FPlace& Place) const
{
	FVersionedNiagaraEmitterData* Data = DataOf(Place.Emitter);
	return Data ? Data->GetEventHandlerByIdUnsafe(Place.UsageId) : nullptr;
}

UNiagaraGraph* FClaireonNiagaraScript::GraphOf(const FPlace& Place) const
{
	const FVersionedNiagaraEmitterData* Data = DataOf(Place.Emitter);
	const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Place.Emitter.IsValid() ? (Data ? Data->GraphSource.Get() : nullptr) : System->GetSystemSpawnScript()->GetLatestSource());
	return Source ? Source->NodeGraph.Get() : nullptr;
}

UNiagaraNodeOutput* FClaireonNiagaraScript::OutputOf(const FPlace& Place) const
{
	const UNiagaraGraph* Graph = GraphOf(Place);
	return Graph ? Graph->FindEquivalentOutputNode(Place.Usage, Place.UsageId) : nullptr;
}

TArray<UNiagaraNodeFunctionCall*> FClaireonNiagaraScript::CallsOf(const FPlace& Stack) const
{
	TArray<UNiagaraNodeFunctionCall*> Calls;
	TSet<const UNiagaraNode*> Seen;
	for (UNiagaraNode* Node = OutputOf(Stack); Node && !Seen.Contains(Node);)
	{
		Seen.Add(Node);
		if (UNiagaraNodeFunctionCall* Call = Cast<UNiagaraNodeFunctionCall>(Node))
		{
			Calls.Insert(Call, 0);
		}
		const UEdGraphPin* In = FindParameterMapInputPin(*Node);
		Node = In && In->LinkedTo.Num() == 1 ? Cast<UNiagaraNode>(In->LinkedTo[0]->GetOwningNode()) : nullptr;
	}
	return Calls;
}

UNiagaraNode* FClaireonNiagaraScript::OverrideNode(UNiagaraNodeFunctionCall* Call)
{
	const UEdGraphPin* In = Call ? FindParameterMapInputPin(*Call) : nullptr;
	UNiagaraNode* Node = In && In->LinkedTo.Num() == 1 ? Cast<UNiagaraNode>(In->LinkedTo[0]->GetOwningNode()) : nullptr;
	// The class of the node is private to the engine module
	return Node && Node->GetClass()->GetFName() == TEXT("NiagaraNodeParameterMapSet") ? Node : nullptr;
}

TArray<FClaireonNiagaraScript::FInput> FClaireonNiagaraScript::InputsOf(const FPlace& Place) const
{
	TArray<FInput> Out;
	if (const UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(Place.Call))
	{
		for (const FNiagaraVariable& Target : Assignment->GetAssignmentTargets())
		{
			FInput Input;
			Input.Variable = FNiagaraVariable(Target.GetType(), FName(TEXT("Module.") + Target.GetName().ToString()));
			Out.Add(Input);
		}
		return Out;
	}
	if (!Place.Call || !Place.Call->FunctionScript || !Place.Call->HasValidScriptAndGraph())
	{
		return Out;
	}
	const FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
	FCompileConstantResolver Resolver = Handle ? FCompileConstantResolver(Handle->GetInstance(), Place.Usage) : FCompileConstantResolver(System, Place.Usage);
	TArray<UEdGraphPin*> Switches;
	TSet<UEdGraphPin*> HiddenSwitches;
	FNiagaraStackGraphUtilities::GetStackFunctionStaticSwitchPins(*Place.Call, Switches, HiddenSwitches, Resolver);
	for (UEdGraphPin* Pin : Switches)
	{
		FInput Input;
		Input.Variable = UEdGraphSchema_Niagara::PinToNiagaraVariable(Pin);
		Input.Switch = Pin;
		Input.bHidden = HiddenSwitches.Contains(Pin);
		Out.Add(Input);
	}
	TArray<FNiagaraVariable> Variables;
	TSet<FNiagaraVariable> Hidden;
	FNiagaraStackGraphUtilities::GetStackFunctionInputs(*Place.Call, Variables, Hidden, Resolver, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
	for (const FNiagaraVariable& Variable : Variables)
	{
		FInput Input;
		Input.Variable = Variable;
		Input.bHidden = Hidden.Contains(Variable);
		if (Variable.GetType().IsValid() && !Out.ContainsByPredicate([&](const FInput& Other) { return Other.Variable.GetName() == Variable.GetName(); }))
		{
			Out.Add(Input);
		}
	}
	return Out;
}

TArray<UNiagaraScript*> FClaireonNiagaraScript::ScriptsOf(const FPlace& Place) const
{
	TArray<UNiagaraScript*> Candidates = { System->GetSystemSpawnScript(), System->GetSystemUpdateScript() };
	if (const FVersionedNiagaraEmitterData* Data = DataOf(Place.Emitter))
	{
		TArray<UNiagaraScript*> EmitterScripts;
		Data->GetScripts(EmitterScripts, /*bCompilableOnly=*/false);
		Candidates.Append(EmitterScripts);
	}
	TArray<UNiagaraScript*> Out;
	for (UNiagaraScript* Script : Candidates)
	{
		if (!Script)
		{
			continue;
		}
		const bool bOwn = Script->IsEquivalentUsage(Place.Usage) && Script->GetUsageId() == Place.UsageId;
		const bool bSystem = Script->IsSystemSpawnScript() || Script->IsSystemUpdateScript();
		if (bOwn)
		{
			Out.Insert(Script, 0);
		}
		// Another handler or stage has values of its own
		else if (bSystem || (Place.Usage != ENiagaraScriptUsage::ParticleEventScript && Script->GetUsage() != Place.Usage && Script->ContainsUsage(Place.Usage)))
		{
			Out.Add(Script);
		}
	}
	return Out;
}

FNiagaraVariable FClaireonNiagaraScript::StoredName(const FPlace& Place, const FInput& Input) const
{
	const FNiagaraVariable Aliased(Input.Variable.GetType(), FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.Variable.GetName()), Place.Call).GetParameterHandleString());
	const FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
	const FString Emitter = Handle && Handle->GetInstance().Emitter ? Handle->GetInstance().Emitter->GetUniqueEmitterName() : FString();
	return FNiagaraUtilities::ConvertVariableToRapidIterationConstantName(Aliased, Emitter.IsEmpty() ? nullptr : *Emitter, Place.Usage);
}

UEdGraphPin* FClaireonNiagaraScript::OverridePin(const FPlace& Place, const FInput& Input)
{
	if (Input.Switch)
	{
		return Input.Switch;
	}
	return FindStackFunctionInputOverridePin(*Place.Call, FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.Variable.GetName()), Place.Call));
}

bool FClaireonNiagaraScript::IsStored(const FPlace& Place, const FInput& Input)
{
	const FNiagaraTypeDefinition& Type = Input.Variable.GetType();
	if (Input.Switch || Type.IsUObject() || (!Type.IsStatic() && (Type == FNiagaraTypeDefinition::GetBoolDef() || Type.IsEnum())))
	{
		return false;
	}
	const UNiagaraGraph* Graph = Place.Call->GetCalledGraph();
	const UNiagaraScriptVariable* Variable = Graph ? Graph->GetScriptVariable(Input.Variable.GetName()) : nullptr;
	return !Variable || Variable->DefaultMode == ENiagaraDefaultMode::Value;
}

const UEdGraphPin* FClaireonNiagaraScript::DefaultPin(const UNiagaraGraph& Graph, const FName& Name)
{
	for (const UEdGraphNode* Node : Graph.Nodes)
	{
		if (!Node || Node->GetClass()->GetFName() != TEXT("NiagaraNodeParameterMapGet"))
		{
			continue;
		}
		const UEdGraphPin* const* Out = Node->Pins.FindByPredicate([&](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Output && Pin->PinName == Name; });
		const FMapProperty* Property = FindFProperty<FMapProperty>(Node->GetClass(), TEXT("PinOutputToPinDefaultPersistentId"));
		if (!Out || !Property)
		{
			continue;
		}
		FScriptMapHelper_InContainer Map(Property, Node);
		const FGuid* Id = reinterpret_cast<const FGuid*>(Map.FindValueFromHash(&(*Out)->PersistentGuid));
		const UEdGraphPin* const* Pin = Id ? Node->Pins.FindByPredicate([&](const UEdGraphPin* Each) { return Each->PersistentGuid == *Id; }) : nullptr;
		if (Pin)
		{
			return *Pin;
		}
	}
	return nullptr;
}

bool FClaireonNiagaraScript::ReadDefault(const FPlace& Place, const FInput& Input, FNiagaraVariable& Out, FString& OutLink)
{
	Out = FNiagaraVariable(Input.Variable.GetType(), Input.Variable.GetName());
	if (UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(Place.Call))
	{
		const int32 Index = Assignment->FindAssignmentTarget(FName(Input.Name()));
		if (Index == INDEX_NONE || Out.IsUObject())
		{
			return false;
		}
		UEdGraphPin* Pin = UEdGraphPin::CreatePin(Place.Call);
		Pin->PinType = UEdGraphSchema_Niagara::TypeDefinitionToPinType(Out.GetType());
		Pin->PinName = Out.GetName();
		Pin->DefaultValue = Assignment->GetAssignmentDefaults()[Index];
		const FNiagaraVariable Value = UEdGraphSchema_Niagara::PinToNiagaraVariable(Pin, true);
		Pin->MarkAsGarbage();
		if (Value.IsDataAllocated())
		{
			Out.SetData(Value.GetData());
		}
		return Value.IsDataAllocated();
	}
	const UNiagaraGraph* Graph = Place.Call->GetCalledGraph();
	const UNiagaraScriptVariable* Variable = Graph ? Graph->GetScriptVariable(Input.Variable.GetName()) : nullptr;
	if (!Variable || Out.IsUObject())
	{
		return false;
	}
	if (Input.Switch)
	{
		Out.AllocateData();
		if (Out.GetType().IsSameBaseDefinition(FNiagaraTypeDefinition::GetBoolDef()))
		{
			Out.SetValue(FNiagaraBool(Variable->GetStaticSwitchDefaultValue() != 0));
		}
		else
		{
			Out.SetValue(FNiagaraInt32{ Variable->GetStaticSwitchDefaultValue() });
		}
		return true;
	}
	if (Variable->DefaultMode == ENiagaraDefaultMode::Binding)
	{
		OutLink = Variable->DefaultBinding.GetName().ToString();
		return false;
	}
	if (Variable->DefaultMode != ENiagaraDefaultMode::Value)
	{
		return false;
	}
	// The graph of the module holds the default that is compiled, the variable can have an old one
	if (const UEdGraphPin* Pin = DefaultPin(*Graph, Input.Variable.GetName()))
	{
		const FNiagaraVariable Value = Pin->LinkedTo.Num() == 0 ? UEdGraphSchema_Niagara::PinToNiagaraVariable(Pin, true) : FNiagaraVariable();
		if (!Value.IsDataAllocated() || Value.GetSizeInBytes() != Out.GetSizeInBytes())
		{
			return false;
		}
		Out.SetData(Value.GetData());
		return true;
	}
	if (!Variable->GetDefaultValueData() || Variable->GetDefaultValueVariant().GetNumBytes() != Out.GetSizeInBytes())
	{
		return false;
	}
	Out.SetData(Variable->GetDefaultValueData());
	return true;
}

bool FClaireonNiagaraScript::ReadValue(const FPlace& Place, const FInput& Input, FNiagaraVariable& Out) const
{
	Out = FNiagaraVariable(Input.Variable.GetType(), Input.Variable.GetName());
	const UEdGraphPin* Pin = OverridePin(Place, Input);
	if (Pin)
	{
		const FNiagaraVariable Value = Pin->LinkedTo.Num() == 0 ? UEdGraphSchema_Niagara::PinToNiagaraVariable(Pin, true) : FNiagaraVariable();
		if (!Value.IsDataAllocated() || Value.GetSizeInBytes() != Out.GetSizeInBytes())
		{
			return false;
		}
		Out.SetData(Value.GetData());
		return true;
	}
	if (IsStored(Place, Input))
	{
		const TArray<UNiagaraScript*> Scripts = ScriptsOf(Place);
		if (const uint8* Data = Scripts.Num() > 0 ? Scripts[0]->RapidIterationParameters.GetParameterData(StoredName(Place, Input)) : nullptr)
		{
			Out.SetData(Data);
			return true;
		}
	}
	FString Link;
	return ReadDefault(Place, Input, Out, Link);
}

// ---------------------------------------------------------------------------------------------------------------------
// Text of the system

FString FClaireonNiagaraScript::Write(bool bDefaults) const
{
	bWriteDefaults = bDefaults;
	FString Out = WriteObject(System, FString());
	WriteUserParameters(Out);
	for (const ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::SystemSpawnScript, ENiagaraScriptUsage::SystemUpdateScript })
	{
		FPlace Stack;
		Stack.Kind = EKind::Stack;
		Stack.Usage = Usage;
		WriteStack(Stack, FString(), Out);
	}
	WriteDefaults(FPlace(), FString(), 0, Out);
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		WriteEmitter(Handle, Out);
	}
	return Out;
}

void FClaireonNiagaraScript::WriteUserParameters(FString& Out) const
{
	const FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
	TArray<FNiagaraVariable> Parameters;
	Store.GetUserParameters(Parameters);
	Parameters.Sort([](const FNiagaraVariable& A, const FNiagaraVariable& B) { return A.GetName().LexicalLess(B.GetName()); });
	for (FNiagaraVariable& Parameter : Parameters)
	{
		const FString Name = TEXT("User.") + Parameter.GetName().ToString();
		const FNiagaraTypeDefinition& Type = Parameter.GetType();
		if (Type.IsDataInterface())
		{
			const UNiagaraDataInterface* Data = Store.GetDataInterface(Parameter);
			Out += FString::Printf(TEXT("%s <- %s\n"), *Name, *Type.GetClass()->GetName());
			Out += Data ? WriteObject(Data, TEXT("  ")) : FString();
			continue;
		}
		if (Type.IsUObject())
		{
			const UObject* Value = Store.GetUObject(Parameter);
			Out += FString::Printf(TEXT("%s:%s = %s\n"), *Name, *TypeText(Type), Value ? *Value->GetPathName() : TEXT("None"));
			continue;
		}
		const FVector* Position = Type == FNiagaraTypeDefinition::GetPositionDef() ? Store.GetPositionParameterValue(FName(Name)) : nullptr;
		const uint8* Data = Store.GetParameterData(Parameter);
		if (Position)
		{
			Parameter.SetValue(FNiagaraPosition(FVector3f(*Position)));
		}
		else if (Data)
		{
			Parameter.SetData(Data);
		}
		Out += FString::Printf(TEXT("%s:%s = %s\n"), *Name, *TypeText(Type), *ValueText(Parameter));
	}
}

void FClaireonNiagaraScript::WriteEmitter(const FNiagaraEmitterHandle& Handle, FString& Out) const
{
	FPlace Emitter;
	Emitter.Kind = EKind::Emitter;
	Emitter.Id = Handle.GetId();
	Emitter.Emitter = Handle.GetId();
	const FString Name = Handle.GetName().ToString();
	const bool bPlain = !Name.Contains(TEXT(" "));
	const int32 From = Out.Len();
	Out += FString::Printf(TEXT("Emitter%s #%s\n"), bPlain ? *(TEXT(" as ") + Name) : TEXT(""), *ShortId(Emitter));
	const FString Indent = TEXT("  ");
	if (!bPlain)
	{
		Out += FString::Printf(TEXT("%sName = \"%s\"\n"), *Indent, *Name);
	}
	if (!Handle.GetIsEnabled())
	{
		Out += Indent + TEXT("Enabled = false\n");
	}
	if (const UObject* Stateless = StatelessOf(Handle))
	{
		Out += Indent + TEXT("# lightweight emitter, it has properties instead of stacks\n") + WriteObject(Stateless, Indent);
		return;
	}
	FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
	if (!Data)
	{
		return;
	}
	Out += WithoutTypeIndex(FClaireonPropertyText::WriteStruct(FVersionedNiagaraEmitterData::StaticStruct(), Data, Handle.GetInstance().Emitter, Indent));
	for (const ENiagaraScriptUsage Usage : { ENiagaraScriptUsage::EmitterSpawnScript, ENiagaraScriptUsage::EmitterUpdateScript, ENiagaraScriptUsage::ParticleSpawnScript, ENiagaraScriptUsage::ParticleUpdateScript })
	{
		FPlace Stack = Emitter;
		Stack.Kind = EKind::Stack;
		Stack.Usage = Usage;
		WriteStack(Stack, Indent, Out);
	}
	for (const FPlace& Place : TArray<FPlace>(All()))
	{
		if (Place.Emitter != Emitter.Id)
		{
			continue;
		}
		if (Place.Kind == EKind::Event)
		{
			Out += FString::Printf(TEXT("%sEventHandler #%s\n"), *Indent, *ShortId(Place));
			Out += FClaireonPropertyText::WriteStruct(FNiagaraEventScriptProperties::StaticStruct(), EventOf(Place), Handle.GetInstance().Emitter, Indent + TEXT("  "));
			WriteStack(Place, Indent, Out);
		}
		else if (Place.Kind == EKind::Stage && Place.Object)
		{
			Out += FString::Printf(TEXT("%sSimulationStage #%s\n"), *Indent, *ShortId(Place));
			if (!CastChecked<UNiagaraSimulationStageBase>(Place.Object)->bEnabled)
			{
				Out += Indent + TEXT("  Enabled = false\n");
			}
			Out += WriteObject(Place.Object, Indent + TEXT("  "));
			WriteStack(Place, Indent, Out);
		}
		else if (Place.Kind == EKind::Renderer)
		{
			FString Class = Place.Object->GetClass()->GetName();
			Class.RemoveFromStart(TEXT("Niagara"));
			Class.RemoveFromEnd(TEXT("Properties"));
			Out += FString::Printf(TEXT("%s%s #%s\n"), *Indent, *Class, *ShortId(Place));
			if (!CastChecked<UNiagaraRendererProperties>(Place.Object)->GetIsEnabled())
			{
				Out += Indent + TEXT("  Enabled = false\n");
			}
			Out += WriteObject(Place.Object, Indent + TEXT("  "));
		}
	}
	WriteDefaults(Emitter, Indent, From, Out);
}

void FClaireonNiagaraScript::WriteDefaults(const FPlace& Owner, const FString& Indent, int32 From, FString& Out) const
{
	const UNiagaraGraph* Graph = GraphOf(Owner);
	if (!Graph)
	{
		return;
	}
	const FString Text = Out.Mid(From);
	TArray<FString> Lines;
	for (const TPair<FNiagaraVariable, TObjectPtr<UNiagaraScriptVariable>>& Pair : Graph->GetAllMetaData())
	{
		const UNiagaraScriptVariable* Data = Pair.Value;
		const FString Name = Pair.Key.GetName().ToString();
		const FNiagaraTypeDefinition& Type = Pair.Key.GetType();
		if (!Data || Data->GetIsStaticSwitch() || Type.IsDataInterface() || Type.IsUObject() || Name.StartsWith(TEXT("Module.")) || Name.StartsWith(TEXT("User.")) || Name.StartsWith(TEXT("Engine.")) || !Text.Contains(Name))
		{
			continue;
		}
		if (Data->DefaultMode == ENiagaraDefaultMode::Binding)
		{
			Lines.Add(FString::Printf(TEXT("%sDefault.%s:%s <- %s\n"), *Indent, *Name, *TypeText(Type), *Data->DefaultBinding.GetName().ToString()));
		}
		else if (Data->DefaultMode == ENiagaraDefaultMode::Custom)
		{
			Lines.Add(FString::Printf(TEXT("%s# %s has a default made of nodes, it is not in this text\n"), *Indent, *Name));
		}
		else if (Data->DefaultMode == ENiagaraDefaultMode::Value)
		{
			// Without data of its own the value is zero
			FNiagaraVariable Value(Type, NAME_None);
			Value.AllocateData();
			if (Data->GetDefaultValueData() && Data->GetDefaultValueVariant().GetNumBytes() == Type.GetSize())
			{
				Value.SetData(Data->GetDefaultValueData());
			}
			Lines.Add(FString::Printf(TEXT("%sDefault.%s:%s = %s\n"), *Indent, *Name, *TypeText(Type), *ValueText(Value)));
		}
	}
	Lines.Sort();
	Out += FString::Join(Lines, TEXT(""));
}

void FClaireonNiagaraScript::WriteStack(const FPlace& Stack, const FString& Indent, FString& Out) const
{
	const TArray<UNiagaraNodeFunctionCall*> Calls = CallsOf(Stack);
	if (Stack.Kind == EKind::Stack && Calls.Num() > 0)
	{
		for (const TPair<const TCHAR*, ENiagaraScriptUsage>& Name : StackNames)
		{
			if (Name.Value == Stack.Usage)
			{
				Out += Indent + Name.Key + TEXT("\n");
			}
		}
	}
	for (UNiagaraNodeFunctionCall* Call : Calls)
	{
		FPlace Place = Stack;
		Place.Kind = EKind::Call;
		Place.Id = Call->NodeGuid;
		Place.Call = Call;
		Place.Object = nullptr;
		const FString Name = Call->GetFunctionName();
		const FString Script = ScriptText(Call->FunctionScript);
		const bool bSet = Call->IsA<UNiagaraNodeAssignment>();
		// The name counts when other parts read what this module writes
		const bool bNamed = !bSet && Call->FunctionScript && Name != Call->FunctionScript->GetName() && !Name.Contains(TEXT(" "));
		Out += FString::Printf(TEXT("%s  %s%s #%s"), *Indent, bSet ? TEXT("SetParameters") : *Script, bNamed ? *(TEXT(" as ") + Name) : TEXT(""), *ShortId(Place));
		Out += TEXT("\n");
		if (Call->GetDesiredEnabledState() == ENodeEnabledState::Disabled)
		{
			Out += Indent + TEXT("    Enabled = false\n");
		}
		WriteCall(Place, Indent + TEXT("    "), Out);
	}
}

void FClaireonNiagaraScript::WriteCall(const FPlace& Place, const FString& Indent, FString& Out) const
{
	const UNiagaraScript* Asset = Place.Call->IsA<UNiagaraNodeAssignment>() ? nullptr : Place.Call->FunctionScript.Get();
	if (Asset && Asset->IsVersioningEnabled() && Place.Call->SelectedScriptVersion.IsValid() && Place.Call->SelectedScriptVersion != Asset->GetExposedVersion().VersionGuid)
	{
		const FVersionedNiagaraScriptData* Version = Asset->GetScriptData(Place.Call->SelectedScriptVersion);
		Out += Indent + (Version ? FString::Printf(TEXT("Version = %d.%d\n"), Version->Version.MajorVersion, Version->Version.MinorVersion) : TEXT("# missing version\n"));
	}
	for (const FInput& Input : InputsOf(Place))
	{
		if (!Input.bHidden)
		{
			WriteInput(Place, Input, Indent, Out);
		}
	}
}

void FClaireonNiagaraScript::WriteInput(const FPlace& Place, const FInput& Input, const FString& Indent, FString& Out) const
{
	const bool bSet = Place.Call->IsA<UNiagaraNodeAssignment>();
	const FString Name = Indent + Input.Name().TrimEnd() + (bSet ? TEXT(":") + TypeText(Input.Variable.GetType()) : FString());
	const UEdGraphPin* Pin = OverridePin(Place, Input);
	const UEdGraphPin* From = Pin && Pin->LinkedTo.Num() == 1 ? Pin->LinkedTo[0] : nullptr;
	if (!From)
	{
		FNiagaraVariable Value;
		FNiagaraVariable Default;
		FString Link;
		const bool bValue = ReadValue(Place, Input, Value);
		const bool bDefault = ReadDefault(Place, Input, Default, Link);
		const bool bSame = bDefault ? bValue && FMemory::Memcmp(Value.GetData(), Default.GetData(), Value.GetSizeInBytes()) == 0 : !Pin;
		if (bSame && !bSet && !bWriteDefaults)
		{
			return;
		}
		if (bValue)
		{
			Out += FString::Printf(TEXT("%s = %s\n"), *Name, *ValueText(Value));
		}
		else if (!Link.IsEmpty())
		{
			Out += FString::Printf(TEXT("%s <- %s\n"), *Name, *Link);
		}
		else if (Input.Variable.GetType().IsDataInterface())
		{
			Out += FString::Printf(TEXT("%s <- %s\n"), *Name, *Input.Variable.GetType().GetClass()->GetName());
		}
		else
		{
			Out += FString::Printf(TEXT("%s# %s:%s keeps the default of the module\n"), *Indent, *Input.Name(), *TypeText(Input.Variable.GetType()));
		}
		return;
	}
	UEdGraphNode* Node = From->GetOwningNode();
	if (Node->IsA<UNiagaraNodeInput>())
	{
		const FObjectProperty* DataProperty = FindFProperty<FObjectProperty>(UNiagaraNodeInput::StaticClass(), TEXT("DataInterface"));
		const FObjectProperty* AssetProperty = FindFProperty<FObjectProperty>(UNiagaraNodeInput::StaticClass(), TEXT("ObjectAsset"));
		if (const UObject* Data = DataProperty->GetObjectPropertyValue_InContainer(Node))
		{
			Out += FString::Printf(TEXT("%s <- %s\n"), *Name, *Data->GetClass()->GetName());
			Out += WriteObject(Data, Indent + TEXT("  "));
			return;
		}
		const UObject* Asset = AssetProperty->GetObjectPropertyValue_InContainer(Node);
		Out += FString::Printf(TEXT("%s = %s\n"), *Name, Asset ? *Asset->GetPathName() : TEXT("None"));
		return;
	}
	if (Node->IsA<UNiagaraNodeCustomHlsl>())
	{
		FString Code;
		FindFProperty<FStrProperty>(UNiagaraNodeCustomHlsl::StaticClass(), TEXT("CustomHlsl"))->GetValue_InContainer(Node, &Code);
		Out += FString::Printf(TEXT("%s <- hlsl \"%s\"\n"), *Name, *Code.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")));
		return;
	}
	if (UNiagaraNodeFunctionCall* Dynamic = Cast<UNiagaraNodeFunctionCall>(Node))
	{
		FPlace Inner = Place;
		Inner.Id = Dynamic->NodeGuid;
		Inner.Call = Dynamic;
		Inner.bDynamic = true;
		Out += FString::Printf(TEXT("%s <- %s #%s\n"), *Name, *ScriptText(Dynamic->FunctionScript), *ShortId(Inner));
		WriteCall(Inner, Indent + TEXT("  "), Out);
		return;
	}
	Out += FString::Printf(TEXT("%s <- %s\n"), *Name, *From->PinName.ToString());
}

FString FClaireonNiagaraScript::WriteObject(const UObject* Object, const FString& Indent) const
{
	FString Out;
	TSet<FName> Done;
	// The class default has no bindings, they are set in a new object
	TStrongObjectPtr<UObject>& Fresh = NewObjects.FindOrAdd(Object->GetClass());
	if (!Fresh)
	{
		Fresh = TStrongObjectPtr<UObject>(Object == System ? Object->GetArchetype() : NewObject<UObject>(GetTransientPackage(), Object->GetClass()));
	}
	const UObject* Defaults = Fresh.Get();
	for (TFieldIterator<FObjectProperty> It(Object->GetClass()); It; ++It)
	{
		const UNiagaraRendererProperties* Value = It->HasAnyPropertyFlags(CPF_Edit) ? Cast<UNiagaraRendererProperties>(It->GetObjectPropertyValue_InContainer(Object)) : nullptr;
		if (!Value)
		{
			continue;
		}
		// A merge with the parent emitter makes the renderers again, a link can still have the old one
		const FPlace* Part = All().FindByPredicate([Value](const FPlace& Place)
			{
				return Place.Kind == EKind::Renderer && (Place.Object == Value || (Place.Id == Value->GetMergeId() && Place.Object->GetOuter() == Value->GetOuter()));
			});
		Done.Add(It->GetFName());
		Out += FString::Printf(TEXT("%s%s%s = %s\n"), *Indent, Part ? TEXT("") : TEXT("# removed renderer: "), *It->GetName(), Part ? *(TEXT("#") + ShortId(*Part)) : *Value->GetName());
	}
	const UNiagaraRendererProperties* Renderer = Cast<UNiagaraRendererProperties>(Object);
	const ENiagaraRendererSourceDataMode Source = Renderer ? Renderer->GetCurrentSourceMode() : ENiagaraRendererSourceDataMode::Particles;
	for (TFieldIterator<FStructProperty> It(Object->GetClass()); It; ++It)
	{
		const void* Value = It->ContainerPtrToValuePtr<void>(Object);
		const void* Default = It->ContainerPtrToValuePtr<void>(Defaults);
		if (!It->HasAnyPropertyFlags(CPF_Edit))
		{
			continue;
		}
		if (It->Struct == FNiagaraVariableAttributeBinding::StaticStruct())
		{
			Done.Add(It->GetFName());
			const FNiagaraVariableAttributeBinding* Binding = static_cast<const FNiagaraVariableAttributeBinding*>(Value);
			if (!Binding->MatchesDefault(*static_cast<const FNiagaraVariableAttributeBinding*>(Default), Source))
			{
				Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *It->GetName(), *Binding->GetName().ToString());
			}
		}
		else if (It->Struct == FNiagaraUserParameterBinding::StaticStruct())
		{
			Done.Add(It->GetFName());
			const FName Name = static_cast<const FNiagaraUserParameterBinding*>(Value)->Parameter.GetName();
			if (Name != static_cast<const FNiagaraUserParameterBinding*>(Default)->Parameter.GetName())
			{
				Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *It->GetName(), *Name.ToString());
			}
		}
		else if (It->Struct->IsChildOf(FNiagaraParameterBinding::StaticStruct()))
		{
			Done.Add(It->GetFName());
			FNiagaraParameterBinding* Binding = const_cast<FNiagaraParameterBinding*>(static_cast<const FNiagaraParameterBinding*>(Value));
			if (Binding->IsSetToDefault())
			{
				continue;
			}
			FString Text = Binding->AliasedParameter.GetName().ToString();
			if (Binding->AliasedParameter.GetName().IsNone() && Binding->HasDefaultValueEditorOnly())
			{
				FNiagaraVariable Number(Binding->GetDefaultAliasedParameter().GetType(), NAME_None);
				Number.SetData(Binding->GetDefaultValueEditorOnly().GetData());
				Text = ValueText(Number);
			}
			Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *It->GetName(), *Text);
		}
		else if (It->Struct == FRichCurve::StaticStruct())
		{
			Done.Add(It->GetFName());
			const FRichCurve* Curve = static_cast<const FRichCurve*>(Value);
			const FString Keys = KeysText(*Curve);
			if (Keys != KeysText(*static_cast<const FRichCurve*>(Default)))
			{
				Out += FString::Printf(TEXT("%s%s = %s\n"), *Indent, *It->GetName(), *Keys);
			}
			for (const TCHAR* Side : { TEXT("PreInfinityExtrap"), TEXT("PostInfinityExtrap") })
			{
				const FProperty* Extrapolation = FRichCurve::StaticStruct()->FindPropertyByName(Side);
				if (Extrapolation && !Extrapolation->Identical_InContainer(Curve, Default))
				{
					FClaireonPropertyText::WriteValue(Extrapolation, It->GetName() + TEXT(".") + Side, Extrapolation->ContainerPtrToValuePtr<void>(Curve), Object, Indent, Out);
				}
			}
		}
	}
	return Out + WithoutTypeIndex(FClaireonPropertyText::Write(Object, Indent, Done));
}

FString FClaireonNiagaraScript::WithoutTypeIndex(const FString& Text)
{
	if (!Text.Contains(TEXT("RegisteredTypeIndex=")))
	{
		return Text;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	FString Out;
	for (const FString& Line : Lines)
	{
		FString Name;
		const bool bIndex = Line.Contains(TEXT("RegisteredTypeIndex=")) && Line.Split(TEXT(" = "), &Name, nullptr);
		Out += bIndex ? FString::Printf(TEXT("%s# %s is changed, a script cannot set it\n"), *Name.Left(Name.Len() - Name.TrimStart().Len()), *Name.TrimStart()) : Line + TEXT("\n");
	}
	return Out;
}

const TMultiMap<FString, FSoftObjectPath>& FClaireonNiagaraScript::ScriptPaths() const
{
	if (Paths.Num() == 0)
	{
		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByClass(UNiagaraScript::StaticClass()->GetClassPathName(), Assets, true);
		for (const FAssetData& Asset : Assets)
		{
			Paths.Add(Asset.AssetName.ToString().ToLower(), Asset.GetSoftObjectPath());
		}
	}
	return Paths;
}

FString FClaireonNiagaraScript::ScriptText(const UNiagaraScript* Script) const
{
	if (!Script)
	{
		return TEXT("MissingScript");
	}
	FString Error;
	const bool bShort = Script->IsIn(System) || (!Script->GetName().Contains(TEXT(" ")) && FindScript(Script->GetName(), Script->GetUsage(), Error) == Script);
	return bShort ? Script->GetName() : Script->GetOutermost()->GetName();
}

FString FClaireonNiagaraScript::TypeText(const FNiagaraTypeDefinition& Type)
{
	const FNiagaraTypeDefinition Plain = Type.IsStatic() ? Type.RemoveStaticDef() : Type;
	const TPair<const TCHAR*, FNiagaraTypeDefinition> Short[] = {
		{ TEXT("float"), FNiagaraTypeDefinition::GetFloatDef() }, { TEXT("int"), FNiagaraTypeDefinition::GetIntDef() }, { TEXT("bool"), FNiagaraTypeDefinition::GetBoolDef() },
		{ TEXT("vector2"), FNiagaraTypeDefinition::GetVec2Def() }, { TEXT("vector"), FNiagaraTypeDefinition::GetVec3Def() }, { TEXT("vector4"), FNiagaraTypeDefinition::GetVec4Def() },
		{ TEXT("color"), FNiagaraTypeDefinition::GetColorDef() }, { TEXT("quat"), FNiagaraTypeDefinition::GetQuatDef() }, { TEXT("position"), FNiagaraTypeDefinition::GetPositionDef() }
	};
	for (const TPair<const TCHAR*, FNiagaraTypeDefinition>& Pair : Short)
	{
		if (Pair.Value == Plain)
		{
			return Pair.Key;
		}
	}
	return Plain.GetName();
}

bool FClaireonNiagaraScript::Fits(const FNiagaraTypeDefinition& From, const FNiagaraTypeDefinition& To)
{
	return FNiagaraUtilities::AreTypesAssignable(From, To) || (From == FNiagaraTypeDefinition::GetVec3Def() && To == FNiagaraTypeDefinition::GetPositionDef());
}

FString FClaireonNiagaraScript::ValueText(const FNiagaraVariable& Value)
{
	if (!Value.IsDataAllocated())
	{
		return TEXT("None");
	}
	const FNiagaraTypeDefinition& Type = Value.GetType();
	if (UEnum* Enum = Type.GetEnum())
	{
		const int32 Index = Enum->GetIndexByValue(*reinterpret_cast<const int32*>(Value.GetData()));
		return Index == INDEX_NONE ? FString::FromInt(*reinterpret_cast<const int32*>(Value.GetData())) : Enum->GetAuthoredNameStringByIndex(Index);
	}
	if (Type.IsSameBaseDefinition(FNiagaraTypeDefinition::GetBoolDef()))
	{
		return *reinterpret_cast<const int32*>(Value.GetData()) != 0 ? TEXT("true") : TEXT("false");
	}
	if (Type.IsSameBaseDefinition(FNiagaraTypeDefinition::GetIntDef()))
	{
		return FString::FromInt(*reinterpret_cast<const int32*>(Value.GetData()));
	}
	if (Type.IsSameBaseDefinition(FNiagaraTypeDefinition::GetFloatDef()))
	{
		return FString::SanitizeFloat(*reinterpret_cast<const float*>(Value.GetData()), 0);
	}
	FString Text;
	Type.GetScriptStruct()->ExportText(Text, Value.GetData(), nullptr, nullptr, PPF_None, nullptr);
	return FClaireonPropertyText::ShortNumbers(Text);
}

FString FClaireonNiagaraScript::KeysText(const FRichCurve& Curve)
{
	TArray<FString> Out;
	for (const FRichCurveKey& Key : Curve.GetConstRefOfKeys())
	{
		FString Text = FString::Printf(TEXT("%s: %s"), *FString::SanitizeFloat(Key.Time, 0), *FString::SanitizeFloat(Key.Value, 0));
		if (Key.InterpMode == RCIM_Linear || Key.InterpMode == RCIM_Constant)
		{
			Text += Key.InterpMode == RCIM_Linear ? TEXT(" linear") : TEXT(" constant");
		}
		else if (Key.InterpMode == RCIM_Cubic && (Key.TangentMode == RCTM_User || Key.TangentMode == RCTM_Break))
		{
			Text += FString::Printf(TEXT(" %s %s"), Key.TangentMode == RCTM_User ? TEXT("user") : TEXT("break"), *FString::SanitizeFloat(Key.ArriveTangent, 0));
			if (Key.ArriveTangent != Key.LeaveTangent)
			{
				Text += TEXT(" ") + FString::SanitizeFloat(Key.LeaveTangent, 0);
			}
		}
		else if (Key.InterpMode == RCIM_Cubic && Key.TangentMode == RCTM_SmartAuto)
		{
			Text += TEXT(" smart");
		}
		Out.Add(Text);
	}
	return Out.Num() > 0 ? FString::Join(Out, TEXT(" | ")) : TEXT("none");
}

// ---------------------------------------------------------------------------------------------------------------------
// Script

bool FClaireonNiagaraScript::Run(const FString& Script, FString& OutError)
{
	const auto ModifyGraph = [](UNiagaraScriptSourceBase* Base)
	{
		UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Base);
		if (!Source || !Source->NodeGraph)
		{
			return;
		}
		Source->Modify();
		Source->NodeGraph->Modify();
		for (UEdGraphNode* Node : Source->NodeGraph->Nodes)
		{
			if (Node)
			{
				Node->Modify();
			}
		}
	};
	System->Modify();
	System->GetSystemSpawnScript()->Modify();
	System->GetSystemUpdateScript()->Modify();
	ModifyGraph(System->GetSystemSpawnScript()->GetLatestSource());
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		if (UObject* Stateless = StatelessOf(Handle))
		{
			Stateless->Modify();
			continue;
		}
		FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
		if (!Data)
		{
			continue;
		}
		Handle.GetInstance().Emitter->Modify();
		ModifyGraph(Data->GraphSource);
		TArray<UNiagaraScript*> Scripts;
		Data->GetScripts(Scripts, /*bCompilableOnly=*/false);
		for (UNiagaraScript* Each : Scripts)
		{
			if (Each)
			{
				Each->Modify();
			}
		}
	}

	const FPlace Root;
	bFromOther = FClaireonTreeText::IsFromOther(Script, [this](const FString& Id)
		{
			FPlace Place;
			FString Error;
			return FindId(Id, nullptr, Place, Error);
		});
	const bool bOk = FClaireonTreeText::Run<FPlace>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& Error)
		{
			return RunNodeLine(Line, Above, Out, Error);
		},
		[this](const FPlace& Place, const FString& Line, FString& Error)
		{
			return RunValue(Place, Line, Error);
		},
		[this](const FString& Id, FString& Error)
		{
			return Remove(Id, Error);
		}, OutError, &Root,
		[this](const FPlace& Place, const FString& Line, FPlace& Out, FString& Error)
		{
			return RunLink(Place, Line, Out, Error);
		});
	bFromOther = false;
	for (int32 Index = 0; bOk && Index < Later.Num(); ++Index)
	{
		FString Error;
		if (!RunObjectValue(Later[Index].Key, Later[Index].Value, Error))
		{
			OutError = FString::Printf(TEXT("script line '%s': %s"), *Later[Index].Value, *Error);
			return false;
		}
	}
	return bOk;
}

void FClaireonNiagaraScript::Finish()
{
	System->MarkPackageDirty();
	System->RequestCompile(/*bForce=*/false);
	System->OnSystemPostEditChange().Broadcast(System);
}

FString FClaireonNiagaraScript::CompileErrors() const
{
	System->WaitForCompilationComplete(/*bIncludingGPUShaders=*/false, /*bShowProgress=*/false);
	TArray<UNiagaraScript*> Scripts = { System->GetSystemSpawnScript(), System->GetSystemUpdateScript() };
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		const FVersionedNiagaraEmitterData* Data = Handle.GetIsEnabled() && !StatelessOf(Handle) ? Handle.GetEmitterData() : nullptr;
		if (Data)
		{
			Data->GetScripts(Scripts, /*bCompilableOnly=*/true);
		}
	}
	TArray<FString> Out;
	for (const UNiagaraScript* Script : Scripts)
	{
		if (!Script || Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error)
		{
			continue;
		}
		const int32 Before = Out.Num();
		for (const FNiagaraCompileEvent& Event : Script->GetVMExecutableData().LastCompileEvents)
		{
			if (Event.Severity == FNiagaraCompileEventSeverity::Error)
			{
				Out.AddUnique(Event.Message);
			}
		}
		if (Out.Num() == Before && Before == 0)
		{
			Out.Add(Script->GetName() + TEXT(" does not compile"));
		}
	}
	return FString::Join(Out, TEXT("\n"));
}

FString FClaireonNiagaraScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d value(s) set"), ValuesSet);
	if (Removed > 0)
	{
		Out += FString::Printf(TEXT(", %d removed"), Removed);
	}
	for (const FPlace& Place : Added)
	{
		FString Name;
		if (Place.Kind == EKind::Emitter)
		{
			const FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
			Name = Handle ? Handle->GetName().ToString() : FString();
		}
		else
		{
			Name = Place.Call ? Place.Call->GetFunctionName() : Place.Object ? Place.Object->GetClass()->GetName() : Place.Kind == EKind::Event ? TEXT("EventHandler") : TEXT("SimulationStage");
		}
		// A later line can remove a new part
		if (All().ContainsByPredicate([&](const FPlace& Other) { return Other.Id == Place.Id && Other.Emitter == Place.Emitter; }))
		{
			Out += FString::Printf(TEXT("\nadded %s #%s"), *Name, *ShortId(Place));
		}
	}
	TSet<FString> Useless;
	for (const TPair<FPlace, FString>& Each : Touched)
	{
		TArray<FString> Modes;
		bool bHidden = false;
		for (const FInput& Input : InputsOf(Each.Key))
		{
			bHidden |= Input.bHidden && Input.Name() == Each.Value;
			if (Input.Switch && !Input.bHidden)
			{
				Modes.Add(Input.Name());
			}
		}
		if (bHidden)
		{
			Useless.Add(FString::Printf(TEXT("\n'%s' of %s has no effect, the modes of the module hide it: %s"), *Each.Value, *Each.Key.Call->GetFunctionName(), *FString::Join(Modes, TEXT(", "))));
		}
	}
	for (const FString& Note : Useless)
	{
		Out += Note;
	}
	for (const FString& Note : Notes)
	{
		Out += TEXT("\n") + Note;
	}
	return Out;
}

bool FClaireonNiagaraScript::FindStack(const FString& Name, ENiagaraScriptUsage& Out)
{
	for (const TPair<const TCHAR*, ENiagaraScriptUsage>& Stack : StackNames)
	{
		if (Name.Equals(Stack.Key, ESearchCase::IgnoreCase))
		{
			Out = Stack.Value;
			return true;
		}
	}
	return false;
}

bool FClaireonNiagaraScript::RunNodeLine(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& OutError)
{
	const bool bInStack = Above && (Above->Kind == EKind::Stack || Above->Kind == EKind::Event || Above->Kind == EKind::Stage);
	const bool bNew = bFromOther && !Line.Class.IsEmpty() && !Names.Contains(Line.Id);
	if (!Line.Id.IsEmpty() && !bNew)
	{
		if (!FindId(Line.Id, Above, Out, OutError))
		{
			return false;
		}
		if (Out.Kind == EKind::Emitter)
		{
			FNiagaraEmitterHandle* Handle = HandleOf(Out.Emitter);
			OutError = TEXT("an emitter cannot be moved");
			if (!Line.Name.IsEmpty() && Handle->GetName() != FName(*Line.Name))
			{
				Handle->SetName(FName(*Line.Name), *System);
				Changed();
				++ValuesSet;
			}
			return !Above && Line.Index == INDEX_NONE;
		}
		if (Out.Kind == EKind::Call)
		{
			const bool bSet = Out.Call->IsA<UNiagaraNodeAssignment>();
			const FString Class = bSet ? TEXT("SetParameters") : ScriptText(Out.Call->FunctionScript);
			if (!Line.Class.IsEmpty() && !Line.Class.Equals(Class, ESearchCase::IgnoreCase) && !FPackageName::GetShortName(Class).Equals(FPackageName::GetShortName(Line.Class), ESearchCase::IgnoreCase))
			{
				OutError = FString::Printf(TEXT("'#%s' is '%s', not '%s'"), *Line.Id, *Class, *Line.Class);
				return false;
			}
			if (!Line.Name.IsEmpty() && !Line.Name.Equals(Out.Call->GetFunctionName(), ESearchCase::IgnoreCase))
			{
				OutError = TEXT("the name of a module cannot be changed, other parts read it");
				return false;
			}
			const bool bSameStack = !Above || (Above->Emitter == Out.Emitter && Above->Usage == Out.Usage && Above->UsageId == Out.UsageId);
			if (Line.Index == INDEX_NONE && bSameStack)
			{
				return true;
			}
			if (Out.bDynamic || (Above && !bInStack))
			{
				OutError = TEXT("only a module can be moved, and only to a stack");
				return false;
			}
			if (!MoveModule(Out, Above, Line.Index, OutError))
			{
				return false;
			}
			if (Above)
			{
				Out.Usage = Above->Usage;
				Out.UsageId = Above->UsageId;
			}
			return true;
		}
		if (Above && Above->Emitter != Out.Emitter)
		{
			OutError = FString::Printf(TEXT("'#%s' belongs to another emitter"), *Line.Id);
			return false;
		}
		if (Line.Index != INDEX_NONE)
		{
			const FVersionedNiagaraEmitter Owner = HandleOf(Out.Emitter)->GetInstance();
			if (Out.Kind == EKind::Renderer)
			{
				Owner.Emitter->MoveRenderer(CastChecked<UNiagaraRendererProperties>(Out.Object), FMath::Clamp(Line.Index, 0, DataOf(Out.Emitter)->GetRenderers().Num() - 1), Owner.Version);
			}
			else if (Out.Kind == EKind::Stage)
			{
				Owner.Emitter->MoveSimulationStageToIndex(CastChecked<UNiagaraSimulationStageBase>(Out.Object), FMath::Clamp(Line.Index, 0, DataOf(Out.Emitter)->GetSimulationStages().Num() - 1), Owner.Version);
			}
			else
			{
				OutError = TEXT("an event handler cannot be moved");
				return false;
			}
			Changed();
		}
		return true;
	}

	if (!bNew && !Line.Name.IsEmpty() && Names.Contains(Line.Name))
	{
		OutError = FString::Printf(TEXT("the name '%s' is taken by another new part"), *Line.Name);
		return false;
	}
	ENiagaraScriptUsage Usage;
	if (FindStack(Line.Class, Usage))
	{
		const bool bSystem = Usage == ENiagaraScriptUsage::SystemSpawnScript || Usage == ENiagaraScriptUsage::SystemUpdateScript;
		if (bSystem ? Above != nullptr : !Above || Above->Kind != EKind::Emitter)
		{
			OutError = bSystem ? TEXT("a stack of the system is not indented") : TEXT("this stack goes under an emitter: '#EmitterName'");
			return false;
		}
		Out.Kind = EKind::Stack;
		Out.Emitter = Above ? Above->Emitter : FGuid();
		Out.Usage = Usage;
		if (!OutputOf(Out))
		{
			OutError = FString::Printf(TEXT("there is no '%s' here"), *Line.Class);
			return false;
		}
		return true;
	}
	if (bNew && bInStack && !Above->Emitter.IsValid())
	{
		// A new system has a module of its own there
		const FPlace* Same = All().FindByPredicate([&](const FPlace& Place)
			{
				return Place.Kind == EKind::Call && !Place.bDynamic && !Place.Emitter.IsValid() && Place.Usage == Above->Usage && Line.Class.Equals(ScriptText(Place.Call->FunctionScript), ESearchCase::IgnoreCase)
					&& !Added.ContainsByPredicate([&Place](const FPlace& Other) { return Other.Id == Place.Id; });
			});
		if (Same)
		{
			Out = *Same;
			Names.Add(Line.Id, Out);
			return true;
		}
	}
	bool bOk = false;
	if (!Above)
	{
		bOk = AddEmitter(Line, Out, OutError);
	}
	else if (bInStack)
	{
		bOk = AddModule(Line, *Above, Out, OutError);
	}
	else if (Above->Kind == EKind::Emitter)
	{
		bOk = AddPart(Line, *Above, Out, OutError);
	}
	else
	{
		OutError = FString::Printf(TEXT("'%s' cannot go here. A module goes under a stack, a dynamic input is 'Input <- Script'"), *Line.Class);
	}
	if (bOk)
	{
		Added.Add(Out);
		if (!Line.Name.IsEmpty() && !Names.Contains(Line.Name))
		{
			Names.Add(Line.Name, Out);
		}
		if (bNew)
		{
			Names.Add(Line.Id, Out);
		}
	}
	return bOk;
}

bool FClaireonNiagaraScript::AddEmitter(const FClaireonTreeText::FNodeLine& Line, FPlace& Out, FString& OutError)
{
	const bool bEmpty = Line.Class.Equals(TEXT("Emitter"), ESearchCase::IgnoreCase);
	UNiagaraEmitter* Template = nullptr;
	if (bEmpty)
	{
		Template = Cast<UNiagaraEmitter>(GetDefault<UNiagaraEditorSettings>()->DefaultEmptyEmitter.TryLoad());
	}
	else if (Line.Class.StartsWith(TEXT("/")))
	{
		Template = LoadObject<UNiagaraEmitter>(nullptr, *Line.Class, nullptr, LOAD_NoWarn | LOAD_Quiet);
	}
	else
	{
		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByClass(UNiagaraEmitter::StaticClass()->GetClassPathName(), Assets, true);
		Assets.RemoveAll([&](const FAssetData& Asset) { return !Asset.AssetName.ToString().Equals(Line.Class, ESearchCase::IgnoreCase); });
		Template = Assets.Num() == 1 ? Cast<UNiagaraEmitter>(Assets[0].GetAsset()) : nullptr;
	}
	if (!Template || Line.Index != INDEX_NONE)
	{
		OutError = Template ? TEXT("a new emitter goes to the end") : FString::Printf(TEXT("'%s' is not an emitter asset, a stack or 'Emitter'"), *Line.Class);
		return false;
	}
	const FGuid Id = FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Template, Template->GetExposedVersion().VersionGuid);
	Changed();
	FNiagaraEmitterHandle* Handle = HandleOf(Id);
	FVersionedNiagaraEmitterData* Data = DataOf(Id);
	if (!Handle || !Data)
	{
		OutError = TEXT("the emitter was not added");
		return false;
	}
	Out.Kind = EKind::Emitter;
	Out.Id = Id;
	Out.Emitter = Id;
	if (!Line.Name.IsEmpty())
	{
		Handle->SetName(FName(*Line.Name), *System);
	}
	EnsureEmitterGraphChains(System, System->GetEmitterHandles().IndexOfByPredicate([&](const FNiagaraEmitterHandle& Other) { return Other.GetId() == Id; }));
	if (bEmpty)
	{
		// Nothing but what the script lists
		Data->RemoveParent();
		for (const FPlace& Place : TArray<FPlace>(All()))
		{
			if (Place.Emitter == Id && !Place.bDynamic && Place.Kind == EKind::Call)
			{
				TakeOut(Place.Call);
				RemoveStored(Place, Place.Call->GetFunctionName() + TEXT("."));
				RemoveBehind(Place.Call);
			}
			else if (Place.Emitter == Id && Place.Kind == EKind::Renderer)
			{
				Handle->GetInstance().Emitter->RemoveRenderer(CastChecked<UNiagaraRendererProperties>(Place.Object), Handle->GetInstance().Version);
			}
		}
		Changed();
	}
	return true;
}

bool FClaireonNiagaraScript::AddModule(const FClaireonTreeText::FNodeLine& Line, const FPlace& Stack, FPlace& Out, FString& OutError)
{
	UNiagaraNodeOutput* Output = OutputOf(Stack);
	if (!Output)
	{
		OutError = TEXT("the stack has no output");
		return false;
	}
	EnsureGraphInputOutputChain(GraphOf(Stack), Stack.Usage, Stack.UsageId);
	const int32 Index = Line.Index == INDEX_NONE ? INDEX_NONE : FMath::Clamp(Line.Index, 0, CallsOf(Stack).Num());
	UNiagaraNodeFunctionCall* Call = nullptr;
	if (Line.Class.Equals(TEXT("SetParameters"), ESearchCase::IgnoreCase))
	{
		Call = FNiagaraStackGraphUtilities::AddParameterModuleToStack({}, *Output, Index, {});
	}
	else
	{
		UNiagaraScript* Script = FindScript(Line.Class, ENiagaraScriptUsage::Module, OutError);
		if (!Script)
		{
			return false;
		}
		if (!UNiagaraScript::IsSupportedUsageContextForBitmask(Script->GetLatestScriptData()->ModuleUsageBitmask, Stack.Usage))
		{
			OutError = FString::Printf(TEXT("module '%s' does not work in this stack"), *Script->GetName());
			return false;
		}
		Call = FNiagaraStackGraphUtilities::AddScriptModuleToStack(Script, *Output, Index, Line.Name);
	}
	Changed();
	if (!Call)
	{
		OutError = FString::Printf(TEXT("module '%s' was not added"), *Line.Class);
		return false;
	}
	Out = Stack;
	Out.Kind = EKind::Call;
	Out.Object = nullptr;
	Out.Call = Call;
	Out.Id = Call->NodeGuid;
	Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
	return true;
}

void FClaireonNiagaraScript::AddStackNodes(UNiagaraGraph* Graph, ENiagaraScriptUsage Usage, const FGuid& UsageId)
{
	Graph->Modify();
	FGraphNodeCreator<UNiagaraNodeOutput> Creator(*Graph);
	UNiagaraNodeOutput* Output = Creator.CreateNode();
	Output->SetUsage(Usage);
	Output->SetUsageId(UsageId);
	Output->Outputs.Add(FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("Out")));
	Creator.Finalize();
	EnsureGraphInputOutputChain(Graph, Usage, UsageId);
}

bool FClaireonNiagaraScript::AddPart(const FClaireonTreeText::FNodeLine& Line, const FPlace& Emitter, FPlace& Out, FString& OutError)
{
	FVersionedNiagaraEmitterData* Data = DataOf(Emitter.Emitter);
	const FVersionedNiagaraEmitter Owner = HandleOf(Emitter.Emitter)->GetInstance();
	if (!Data || Emitter.Object)
	{
		OutError = TEXT("a lightweight emitter has properties only");
		return false;
	}
	Out = Emitter;
	const bool bEvent = Line.Class.Equals(TEXT("EventHandler"), ESearchCase::IgnoreCase);
	if (bEvent || Line.Class.Equals(TEXT("SimulationStage"), ESearchCase::IgnoreCase))
	{
		UNiagaraScriptSource* Source = CastChecked<UNiagaraScriptSource>(Data->GraphSource);
		Out.Kind = bEvent ? EKind::Event : EKind::Stage;
		Out.Usage = bEvent ? ENiagaraScriptUsage::ParticleEventScript : ENiagaraScriptUsage::ParticleSimulationStageScript;
		if (bEvent)
		{
			FNiagaraEventScriptProperties Event;
			Event.Script = NewObject<UNiagaraScript>(Owner.Emitter, MakeUniqueObjectName(Owner.Emitter, UNiagaraScript::StaticClass(), TEXT("EventScript")), RF_Transactional);
			Event.Script->SetUsage(Out.Usage);
			Event.Script->SetUsageId(FGuid::NewGuid());
			Event.Script->SetLatestSource(Source);
			Out.UsageId = Event.Script->GetUsageId();
			Owner.Emitter->AddEventHandler(Event, Owner.Version);
		}
		else
		{
			UNiagaraSimulationStageGeneric* Stage = NewObject<UNiagaraSimulationStageGeneric>(Owner.Emitter, NAME_None, RF_Transactional);
			Stage->Script = NewObject<UNiagaraScript>(Stage, MakeUniqueObjectName(Stage, UNiagaraScript::StaticClass(), TEXT("SimulationStage")), RF_Transactional);
			Stage->Script->SetUsage(Out.Usage);
			Stage->Script->SetUsageId(Stage->GetMergeId());
			Stage->Script->SetLatestSource(Source);
			Out.UsageId = Stage->Script->GetUsageId();
			Out.Object = Stage;
			Owner.Emitter->AddSimulationStage(Stage, Owner.Version);
		}
		Out.Id = Out.UsageId;
		AddStackNodes(Source->NodeGraph, Out.Usage, Out.UsageId);
		Changed();
		return true;
	}
	UClass* Class = nullptr;
	TArray<FString> Known;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (!It->IsChildOf<UNiagaraRendererProperties>() || It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			continue;
		}
		FString Name = It->GetName();
		Name.RemoveFromStart(TEXT("Niagara"));
		Name.RemoveFromEnd(TEXT("Properties"));
		Known.Add(Name);
		if (Name.Equals(Line.Class, ESearchCase::IgnoreCase))
		{
			Class = *It;
		}
	}
	if (!Class)
	{
		OutError = FString::Printf(TEXT("'%s' is not a part of an emitter. Here go the stacks (modules are under them), EventHandler, SimulationStage and: %s"), *Line.Class, *FString::Join(Known, TEXT(", ")));
		return false;
	}
	UNiagaraRendererProperties* Renderer = NewObject<UNiagaraRendererProperties>(Owner.Emitter, Class, NAME_None, RF_Transactional);
	Owner.Emitter->AddRenderer(Renderer, Owner.Version);
	if (Line.Index != INDEX_NONE)
	{
		Owner.Emitter->MoveRenderer(Renderer, FMath::Clamp(Line.Index, 0, Data->GetRenderers().Num() - 1), Owner.Version);
	}
	Out.Kind = EKind::Renderer;
	Out.Object = Renderer;
	Out.Id = Renderer->GetMergeId();
	Changed();
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Graph of a stack

TArray<UEdGraphPin*> FClaireonNiagaraScript::TakeOut(UNiagaraNode* Node)
{
	// The nodes that set the inputs of a module come before it, all of them start at the module before
	UEdGraphPin* In = FindParameterMapInputPin(*Node);
	while (In && In->LinkedTo.Num() == 1 && In->LinkedTo[0]->GetOwningNode()->GetClass()->GetFName() == TEXT("NiagaraNodeParameterMapSet"))
	{
		In = FindParameterMapInputPin(*CastChecked<UNiagaraNode>(In->LinkedTo[0]->GetOwningNode()));
	}
	UEdGraphPin* Before = In && In->LinkedTo.Num() == 1 ? In->LinkedTo[0] : nullptr;
	UEdGraphPin* NodeOut = FindParameterMapOutputPin(*Node);
	TArray<UEdGraphPin*> Starts;
	if (!Before || !NodeOut)
	{
		return Starts;
	}
	// A linked parameter reads the map through a node of its own, so there can be many starts
	Starts = Before->LinkedTo;
	for (UEdGraphPin* Start : Starts)
	{
		Start->BreakLinkTo(Before);
	}
	for (UEdGraphPin* Next : TArray<UEdGraphPin*>(NodeOut->LinkedTo))
	{
		Next->BreakLinkTo(NodeOut);
		Next->MakeLinkTo(Before);
	}
	return Starts;
}

void FClaireonNiagaraScript::PutIn(UNiagaraNode* Node, const TArray<UEdGraphPin*>& Starts, UEdGraphPin* Before)
{
	UEdGraphPin* NodeOut = FindParameterMapOutputPin(*Node);
	for (UEdGraphPin* Next : TArray<UEdGraphPin*>(Before->LinkedTo))
	{
		Next->BreakLinkTo(Before);
		Next->MakeLinkTo(NodeOut);
	}
	for (UEdGraphPin* Start : Starts)
	{
		Start->MakeLinkTo(Before);
	}
}

void FClaireonNiagaraScript::RemoveBehind(UNiagaraNode* Last)
{
	TArray<UEdGraphNode*> Nodes = { Last };
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		for (const UEdGraphPin* Pin : Nodes[Index]->Pins)
		{
			for (const UEdGraphPin* Linked : Pin->Direction == EGPD_Input ? Pin->LinkedTo : TArray<UEdGraphPin*>())
			{
				Nodes.AddUnique(Linked->GetOwningNode());
			}
		}
	}
	for (UEdGraphNode* Node : Nodes)
	{
		Node->Modify();
		Node->GetGraph()->RemoveNode(Node);
	}
}

bool FClaireonNiagaraScript::MoveModule(const FPlace& Place, const FPlace* Stack, int32 Index, FString& OutError)
{
	const FPlace Target = Stack ? *Stack : Place;
	if (Target.Emitter != Place.Emitter)
	{
		OutError = TEXT("a module cannot go to another emitter, add it there");
		return false;
	}
	const FVersionedNiagaraScriptData* Data = Place.Call->FunctionScript ? Place.Call->FunctionScript->GetLatestScriptData() : nullptr;
	if (Data && !Place.Call->IsA<UNiagaraNodeAssignment>() && !UNiagaraScript::IsSupportedUsageContextForBitmask(Data->ModuleUsageBitmask, Target.Usage))
	{
		OutError = FString::Printf(TEXT("module '%s' does not work in that stack"), *Place.Call->GetFunctionName());
		return false;
	}
	EnsureGraphInputOutputChain(GraphOf(Target), Target.Usage, Target.UsageId);

	// The values stay with the scripts of the stack
	TArray<FPlace> Parts = { Place };
	AddNested(Place, Parts);
	struct FKept
	{
		FPlace Part;
		FInput Input;
		TArray<uint8> Value;
	};
	TArray<FKept> Kept;
	for (const FPlace& Part : Parts)
	{
		const TArray<UNiagaraScript*> Scripts = ScriptsOf(Part);
		for (const FInput& Input : InputsOf(Part))
		{
			const uint8* Value = IsStored(Part, Input) && Scripts.Num() > 0 ? Scripts[0]->RapidIterationParameters.GetParameterData(StoredName(Part, Input)) : nullptr;
			if (Value)
			{
				Kept.Add({ Part, Input, TArray<uint8>(Value, Input.Variable.GetSizeInBytes()) });
			}
		}
		RemoveStored(Part, Part.Call->GetFunctionName() + TEXT("."));
	}

	const TArray<UEdGraphPin*> Starts = TakeOut(Place.Call);
	const TArray<UNiagaraNodeFunctionCall*> Calls = CallsOf(Target);
	const int32 At = Index == INDEX_NONE ? Calls.Num() : FMath::Clamp(Index, 0, Calls.Num());
	UEdGraphPin* Before = nullptr;
	if (At > 0)
	{
		Before = FindParameterMapOutputPin(*Calls[At - 1]);
	}
	else
	{
		UNiagaraNode* First = Calls.Num() > 0 ? static_cast<UNiagaraNode*>(Calls[0]) : OutputOf(Target);
		while (UNiagaraNode* Override = OverrideNode(Cast<UNiagaraNodeFunctionCall>(First)))
		{
			First = Override;
			const UEdGraphPin* In = FindParameterMapInputPin(*First);
			UNiagaraNode* Next = In && In->LinkedTo.Num() == 1 ? Cast<UNiagaraNode>(In->LinkedTo[0]->GetOwningNode()) : nullptr;
			if (!Next || Next->GetClass() != First->GetClass())
			{
				break;
			}
			First = Next;
		}
		const UEdGraphPin* In = FindParameterMapInputPin(*First);
		Before = In && In->LinkedTo.Num() == 1 ? In->LinkedTo[0] : nullptr;
	}
	if (!Before || Starts.Num() == 0)
	{
		OutError = TEXT("the stack is broken, its nodes are not in one line");
		return false;
	}
	PutIn(Place.Call, Starts, Before);
	for (FKept& Each : Kept)
	{
		Each.Part.Usage = Target.Usage;
		Each.Part.UsageId = Target.UsageId;
		for (UNiagaraScript* Script : ScriptsOf(Each.Part))
		{
			Script->RapidIterationParameters.SetParameterData(Each.Value.GetData(), StoredName(Each.Part, Each.Input), true);
		}
	}
	Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
	Changed();
	return true;
}

void FClaireonNiagaraScript::RemoveStored(const FPlace& Place, const FString& Prefix)
{
	const FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
	const FString Emitter = Handle && Handle->GetInstance().Emitter ? Handle->GetInstance().Emitter->GetUniqueEmitterName() : FString();
	const FString Full = FNiagaraUtilities::ConvertVariableToRapidIterationConstantName(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), FName(Prefix + TEXT("_"))), Emitter.IsEmpty() ? nullptr : *Emitter, Place.Usage).GetName().ToString().LeftChop(1);
	for (UNiagaraScript* Script : ScriptsOf(Place))
	{
		TArray<FNiagaraVariableBase> Old;
		for (const FNiagaraVariableWithOffset& Variable : Script->RapidIterationParameters.ReadParameterVariables())
		{
			const FString Name = Variable.GetName().ToString();
			if (Prefix.EndsWith(TEXT(".")) ? Name.StartsWith(Full) : Name == Full)
			{
				Old.Add(Variable);
			}
		}
		for (const FNiagaraVariableBase& Variable : Old)
		{
			Script->RapidIterationParameters.RemoveParameter(Variable);
		}
	}
}

void FClaireonNiagaraScript::RemoveSource(const FPlace& Place, UEdGraphPin* Pin)
{
	for (UEdGraphPin* From : TArray<UEdGraphPin*>(Pin->LinkedTo))
	{
		UEdGraphNode* Node = From->GetOwningNode();
		if (UNiagaraNodeFunctionCall* Dynamic = Cast<UNiagaraNodeFunctionCall>(Node))
		{
			FPlace Inner = Place;
			Inner.Call = Dynamic;
			const FString Prefix = Dynamic->GetFunctionName() + TEXT(".");
			if (UNiagaraNode* Override = OverrideNode(Dynamic))
			{
				for (UEdGraphPin* Own : TArray<UEdGraphPin*>(Override->Pins))
				{
					if (Own->Direction == EGPD_Input && Own->PinName.ToString().StartsWith(Prefix))
					{
						RemoveSource(Inner, Own);
						Override->RemovePin(Own);
					}
				}
			}
			RemoveStored(Inner, Prefix);
		}
		Pin->BreakLinkTo(From);
		const bool bShared = Node->Pins.ContainsByPredicate([](const UEdGraphPin* Other) { return Other->Direction == EGPD_Output && Other->LinkedTo.Num() > 0; });
		if (!bShared)
		{
			Node->Modify();
			Node->GetGraph()->RemoveNode(Node);
		}
	}
}

void FClaireonNiagaraScript::ClearInput(const FPlace& Place, const FInput& Input)
{
	if (Input.Switch)
	{
		FNiagaraVariable Default;
		FString Link;
		FString Text;
		if (ReadDefault(Place, Input, Default, Link) && GetDefault<UEdGraphSchema_Niagara>()->TryGetPinDefaultValueFromNiagaraVariable(Default, Text))
		{
			Input.Switch->DefaultValue = Text;
		}
		return;
	}
	RemoveStored(Place, Place.Call->GetFunctionName() + TEXT(".") + Input.Name());
	UEdGraphPin* Pin = OverridePin(Place, Input);
	if (!Pin)
	{
		return;
	}
	UNiagaraNode* Override = CastChecked<UNiagaraNode>(Pin->GetOwningNode());
	RemoveSource(Place, Pin);
	Override->RemovePin(Pin);
	const bool bUsed = Override->Pins.ContainsByPredicate([](const UEdGraphPin* Other)
	{
		return Other->Direction == EGPD_Input && Other->PinName.ToString().Contains(TEXT("."));
	});
	if (bUsed)
	{
		return;
	}
	// The node sets nothing now
	const UEdGraphPin* In = FindParameterMapInputPin(*Override);
	UEdGraphPin* Before = In && In->LinkedTo.Num() == 1 ? In->LinkedTo[0] : nullptr;
	UEdGraphPin* Out = FindParameterMapOutputPin(*Override);
	if (Before && Out)
	{
		for (UEdGraphPin* Next : TArray<UEdGraphPin*>(Out->LinkedTo))
		{
			Next->BreakLinkTo(Out);
			Next->MakeLinkTo(Before);
		}
		Override->Modify();
		Override->GetGraph()->RemoveNode(Override);
	}
}

UEdGraphPin& FClaireonNiagaraScript::FreshPin(const FPlace& Place, const FInput& Input)
{
	RemoveStored(Place, Place.Call->GetFunctionName() + TEXT(".") + Input.Name());
	if (UEdGraphPin* Old = OverridePin(Place, Input))
	{
		RemoveSource(Place, Old);
		return *Old;
	}
	const UNiagaraGraph* Graph = Place.Call->GetCalledGraph();
	const UNiagaraScriptVariable* Variable = Graph ? Graph->GetScriptVariable(Input.Variable.GetName()) : nullptr;
	return FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Place.Call,
		FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.Variable.GetName()), Place.Call),
		Input.Variable.GetType(), Variable ? Variable->Metadata.GetVariableGuid() : FGuid(), FGuid());
}

// ---------------------------------------------------------------------------------------------------------------------
// Values

void FClaireonNiagaraScript::SplitName(const FString& Text, FString& OutName, FString& OutType)
{
	OutName = Text.TrimStartAndEnd();
	OutType.Reset();
	Text.TrimStartAndEnd().Split(TEXT(":"), &OutName, &OutType);
}

bool FClaireonNiagaraScript::ParseType(const FString& Text, FNiagaraTypeDefinition& Out, FString& OutError)
{
	const FString Alias = Text.Equals(TEXT("int32"), ESearchCase::IgnoreCase) ? TEXT("int") : Text.Equals(TEXT("vector3"), ESearchCase::IgnoreCase) ? TEXT("vector") : Text;
	// The short names come first, the registry also has the double 'Vector' of the engine
	TArray<FNiagaraTypeDefinition> Types = { FNiagaraTypeDefinition::GetVec2Def(), FNiagaraTypeDefinition::GetVec3Def(), FNiagaraTypeDefinition::GetVec4Def(), FNiagaraTypeDefinition::GetColorDef(), FNiagaraTypeDefinition::GetQuatDef(), FNiagaraTypeDefinition::GetPositionDef() };
	Types.Append(FNiagaraTypeRegistry::GetRegisteredTypes());
	for (const FNiagaraTypeDefinition& Type : Types)
	{
		if (!Type.IsStatic() && (TypeText(Type).Equals(Alias, ESearchCase::IgnoreCase) || Type.GetName().Equals(Alias, ESearchCase::IgnoreCase)))
		{
			Out = Type;
			return true;
		}
	}
	OutError = FString::Printf(TEXT("type '%s' not found, use float, int, bool, vector2, vector, vector4, color, quat, position or the name of an enum or a class"), *Text);
	return false;
}

bool FClaireonNiagaraScript::ParseValue(const FString& Text, FNiagaraVariable& InOut, FString& OutError)
{
	const FNiagaraTypeDefinition& Type = InOut.GetType();
	const FString Value = Text.TrimStartAndEnd().TrimQuotes();
	if (Type.IsUObject())
	{
		OutError = TEXT("an object cannot be set here");
		return false;
	}
	InOut.AllocateData();
	if (UEnum* Enum = Type.GetEnum())
	{
		TArray<FString> Known;
		for (int32 Index = 0; Index < Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0); ++Index)
		{
			const FString Name = Enum->GetAuthoredNameStringByIndex(Index);
			if (Name.Equals(Value, ESearchCase::IgnoreCase) || Enum->GetNameStringByIndex(Index).Equals(Value, ESearchCase::IgnoreCase) || Enum->GetDisplayNameTextByIndex(Index).ToString().Equals(Value, ESearchCase::IgnoreCase))
			{
				InOut.SetValue(FNiagaraInt32{ static_cast<int32>(Enum->GetValueByIndex(Index)) });
				return true;
			}
			Known.Add(Name);
		}
		OutError = FString::Printf(TEXT("'%s' is not one of: %s"), *Value, *FString::Join(Known, TEXT(", ")));
		return false;
	}
	if (Type.IsSameBaseDefinition(FNiagaraTypeDefinition::GetBoolDef()))
	{
		OutError = FString::Printf(TEXT("'%s' is not true or false"), *Value);
		InOut.SetValue(FNiagaraBool(Value.ToBool()));
		return Value.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("false"), ESearchCase::IgnoreCase);
	}
	const bool bInt = Type.IsSameBaseDefinition(FNiagaraTypeDefinition::GetIntDef());
	if (bInt || Type.IsSameBaseDefinition(FNiagaraTypeDefinition::GetFloatDef()))
	{
		if (!Value.IsNumeric())
		{
			OutError = FString::Printf(TEXT("'%s' is not a number"), *Value);
			return false;
		}
		if (bInt)
		{
			InOut.SetValue(FNiagaraInt32{ FCString::Atoi(*Value) });
		}
		else
		{
			InOut.SetValue(FNiagaraFloat{ FCString::Atof(*Value) });
		}
		return true;
	}
	UScriptStruct* Struct = Type.GetScriptStruct();
	FStringOutputDevice Errors;
	const TCHAR* End = Struct ? Struct->ImportText(*Value, InOut.GetData(), nullptr, PPF_None, &Errors, Struct->GetName()) : nullptr;
	if (!End || !Errors.IsEmpty())
	{
		FString Example;
		if (Struct)
		{
			const FStructOnScope Empty(Struct);
			Struct->ExportText(Example, Empty.GetStructMemory(), nullptr, nullptr, PPF_None, nullptr);
		}
		OutError = FString::Printf(TEXT("'%s' is not a value of %s, write it as %s"), *Value, *TypeText(Type), *FClaireonPropertyText::ShortNumbers(Example));
		return false;
	}
	return true;
}

bool FClaireonNiagaraScript::ParseKeys(const FString& Text, FRichCurve& Out, FString& OutError)
{
	Out.Reset();
	if (Text.TrimStartAndEnd() == TEXT("none"))
	{
		return true;
	}
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT("|"));
	for (const FString& Part : Parts)
	{
		FString Time;
		FString Rest;
		TArray<FString> Words;
		if (Part.Split(TEXT(":"), &Time, &Rest))
		{
			Rest.ParseIntoArrayWS(Words);
		}
		Time.TrimStartAndEndInline();
		if (!Time.IsNumeric() || Words.Num() == 0 || !Words[0].IsNumeric())
		{
			OutError = FString::Printf(TEXT("key '%s' is not 'time: value', keys are '0: 1 | 0.5: 2 linear | 1: 0'"), *Part.TrimStartAndEnd());
			return false;
		}
		const FKeyHandle Handle = Out.AddKey(FCString::Atof(*Time), FCString::Atof(*Words[0]));
		FRichCurveKey& Key = Out.GetKey(Handle);
		const FString Mode = Words.Num() > 1 ? Words[1].ToLower() : TEXT("auto");
		const bool bSlope = Mode == TEXT("user") || Mode == TEXT("break");
		Key.InterpMode = Mode == TEXT("linear") ? RCIM_Linear : Mode == TEXT("constant") ? RCIM_Constant : RCIM_Cubic;
		Key.TangentMode = Mode == TEXT("user") ? RCTM_User : Mode == TEXT("break") ? RCTM_Break : Mode == TEXT("smart") ? RCTM_SmartAuto : RCTM_Auto;
		if (bSlope && Words.Num() > 2)
		{
			Key.ArriveTangent = FCString::Atof(*Words[2]);
			Key.LeaveTangent = FCString::Atof(*Words.Last());
		}
		const bool bKnown = bSlope || Mode == TEXT("linear") || Mode == TEXT("constant") || Mode == TEXT("auto") || Mode == TEXT("smart");
		if (!bKnown || (bSlope ? Words.Num() < 3 || Words.Num() > 4 || !Words[2].IsNumeric() || !Words.Last().IsNumeric() : Words.Num() > 2))
		{
			OutError = FString::Printf(TEXT("key '%s': after the value comes linear, constant, auto, smart, user <slope> or break <in> <out>"), *Part.TrimStartAndEnd());
			return false;
		}
	}
	Out.AutoSetTangents();
	return true;
}

bool FClaireonNiagaraScript::RunValue(const FPlace& Place, const FString& Line, FString& OutError)
{
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Name = bDelete ? Line.Mid(4) : Line;
	FString Value;
	if (!bDelete)
	{
		Line.Split(TEXT("="), &Name, &Value);
	}
	Name.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	++ValuesSet;

	const bool bEnabled = !bDelete && Name.Equals(TEXT("Enabled"), ESearchCase::IgnoreCase);
	if (bEnabled && !Value.Equals(TEXT("true"), ESearchCase::IgnoreCase) && !Value.Equals(TEXT("false"), ESearchCase::IgnoreCase))
	{
		OutError = TEXT("Enabled is true or false");
		return false;
	}
	if (Name.StartsWith(TEXT("Default.")) && (Place.Kind == EKind::System || Place.Kind == EKind::Emitter))
	{
		OutError = TEXT("a default cannot be removed, write another value");
		return !bDelete && RunDefault(Place, Name, Value, /*bBinding=*/false, OutError);
	}
	switch (Place.Kind)
	{
	case EKind::System:
		if (Name.StartsWith(TEXT("User."), ESearchCase::IgnoreCase))
		{
			if (!bDelete)
			{
				return RunUserValue(Name, Value, OutError);
			}
			TArray<FNiagaraVariable> Parameters;
			System->GetExposedParameters().GetUserParameters(Parameters);
			const FNiagaraVariable* Old = Parameters.FindByPredicate([&](const FNiagaraVariable& Each) { return Name.Equals(TEXT("User.") + Each.GetName().ToString(), ESearchCase::IgnoreCase); });
			if (!Old)
			{
				OutError = FString::Printf(TEXT("parameter '%s' not found"), *Name);
				return false;
			}
			FNiagaraVariable Full = *Old;
			FNiagaraUserRedirectionParameterStore::MakeUserVariable(Full);
			System->GetExposedParameters().RemoveParameter(Full);
			++Removed;
			--ValuesSet;
			return true;
		}
		return FClaireonPropertyText::Apply(System, Line, OutError);
	case EKind::Emitter:
		return RunEmitterValue(Place, Line, OutError);
	case EKind::Event:
	{
		const FVersionedNiagaraEmitterData* Data = DataOf(Place.Emitter);
		const int32 Index = Data->GetEventHandlers().IndexOfByPredicate([&](const FNiagaraEventScriptProperties& Event) { return Event.Script && Event.Script->GetUsageId() == Place.UsageId; });
		return RunEmitterValue(Place, bDelete ? FString::Printf(TEXT("del EventHandlerScriptProps[%d].%s"), Index, *Name) : FString::Printf(TEXT("EventHandlerScriptProps[%d].%s"), Index, *Line), OutError);
	}
	case EKind::Stage:
	case EKind::Renderer:
		if (bEnabled)
		{
			if (UNiagaraRendererProperties* Renderer = Cast<UNiagaraRendererProperties>(Place.Object))
			{
				Renderer->SetIsEnabled(Value.ToBool());
			}
			else
			{
				CastChecked<UNiagaraSimulationStageBase>(Place.Object)->SetEnabled(Value.ToBool());
			}
			return true;
		}
		return RunObjectValue(Place, Line, OutError);
	case EKind::Object:
		return RunObjectValue(Place, Line, OutError);
	case EKind::Stack:
		OutError = TEXT("a stack has no values, write them under a module");
		return false;
	default:
		break;
	}

	if (bEnabled && !Place.bDynamic)
	{
		FNiagaraStackGraphUtilities::SetModuleIsEnabled(*Place.Call, Value.ToBool());
		return true;
	}
	if (!bDelete && Name == TEXT("Version") && Place.Call->FunctionScript && Place.Call->FunctionScript->IsVersioningEnabled())
	{
		return RunVersion(Place, Value, OutError);
	}
	if (!bDelete)
	{
		return RunInput(Place, Name, Value, OutError);
	}
	FInput Input;
	if (!FindInput(Place, Name, Input, OutError))
	{
		return false;
	}
	ClearInput(Place, Input);
	if (UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(Place.Call))
	{
		Assignment->RemoveParameter(FNiagaraVariable(Input.Variable.GetType(), FName(Input.Name())));
	}
	Place.Call->RefreshFromExternalChanges();
	Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
	Changed();
	++Removed;
	--ValuesSet;
	return true;
}

bool FClaireonNiagaraScript::RunVersion(const FPlace& Place, const FString& Value, FString& OutError)
{
	TArray<FString> Known;
	for (const FNiagaraAssetVersion& Version : Place.Call->FunctionScript->GetAllAvailableVersions())
	{
		Known.Add(FString::Printf(TEXT("%d.%d"), Version.MajorVersion, Version.MinorVersion));
		if (Known.Last() == Value)
		{
			FNiagaraScriptVersionUpgradeContext Context;
			Context.bSkipPythonScript = true;
			Place.Call->ChangeScriptVersion(Version.VersionGuid, Context);
			Place.Call->RefreshFromExternalChanges();
			Changed();
			return true;
		}
	}
	OutError = FString::Printf(TEXT("there is no version '%s', there are %s"), *Value, *FString::Join(Known, TEXT(", ")));
	return false;
}

bool FClaireonNiagaraScript::RunDefault(const FPlace& Owner, const FString& Name, const FString& Value, bool bBinding, FString& OutError)
{
	UNiagaraGraph* Graph = GraphOf(Owner);
	FString Plain;
	FString TypeName;
	SplitName(Name.Mid(8), Plain, TypeName);
	UNiagaraScriptVariable* Data = Graph ? Graph->GetScriptVariable(FName(*Plain)) : nullptr;
	FNiagaraTypeDefinition Type;
	if (!TypeName.IsEmpty() && !ParseType(TypeName, Type, OutError))
	{
		return false;
	}
	if (!Graph || (TypeName.IsEmpty() && !Data) || !Plain.Contains(TEXT(".")))
	{
		OutError = FString::Printf(TEXT("'%s': a default is 'Default.Particles.Heat:float = 1', in an emitter or not indented"), *Name);
		return false;
	}
	if (Data && !TypeName.IsEmpty() && Data->Variable.GetType() != Type)
	{
		OutError = FString::Printf(TEXT("'%s' is %s"), *Plain, *TypeText(Data->Variable.GetType()));
		return false;
	}
	FNiagaraVariable Parameter(Data ? Data->Variable.GetType() : Type, FName(*Plain));
	if (Parameter.GetType().IsDataInterface() || Parameter.GetType().IsUObject() || (!bBinding && !ParseValue(Value, Parameter, OutError)))
	{
		OutError = OutError.IsEmpty() ? FString::Printf(TEXT("'%s' has no default"), *Plain) : OutError;
		return false;
	}
	if (!Data)
	{
		Data = NewObject<UNiagaraScriptVariable>(Graph, NAME_None, RF_Transactional);
		Data->Init(FNiagaraVariable(Parameter.GetType(), Parameter.GetName()), FNiagaraVariableMetaData());
		Graph->GetAllMetaData().Add(FNiagaraVariable(Parameter.GetType(), Parameter.GetName()), Data);
	}
	Data->Modify();
	Data->DefaultMode = bBinding ? ENiagaraDefaultMode::Binding : ENiagaraDefaultMode::Value;
	if (bBinding)
	{
		Data->DefaultBinding.SetName(FName(*Value));
	}
	else
	{
		Data->SetDefaultValueData(Parameter.GetData());
	}
	Data->UpdateChangeId();
	Graph->NotifyGraphChanged();
	return true;
}

bool FClaireonNiagaraScript::RunEmitterValue(const FPlace& Place, const FString& Line, FString& OutError)
{
	FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
	FString Name;
	FString Value;
	if (Place.Kind == EKind::Emitter && Line.Split(TEXT("="), &Name, &Value))
	{
		Name.TrimEndInline();
		Value.TrimStartAndEndInline();
		if (Name == TEXT("Enabled"))
		{
			Handle->SetIsEnabled(Value.ToBool(), *System, /*bRecompileIfChanged=*/false);
			return true;
		}
		if (Name == TEXT("Name"))
		{
			Handle->SetName(FName(*Value.TrimQuotes()), *System);
			Changed();
			return true;
		}
	}
	if (Place.Object && Place.Kind == EKind::Emitter)
	{
		return FClaireonPropertyText::Apply(Place.Object, Line, OutError);
	}
	const FVersionedNiagaraEmitter Owner = Handle->GetInstance();
	const FArrayProperty* Versions = FindFProperty<FArrayProperty>(UNiagaraEmitter::StaticClass(), TEXT("VersionData"));
	FScriptArrayHelper_InContainer Helper(Versions, Owner.Emitter);
	const FVersionedNiagaraEmitterData* Data = DataOf(Place.Emitter);
	int32 Index = 0;
	while (Index < Helper.Num() && Helper.GetRawPtr(Index) != reinterpret_cast<const uint8*>(Data))
	{
		++Index;
	}
	const bool bDelete = Line.StartsWith(TEXT("del "));
	if (!FClaireonPropertyText::Apply(Owner.Emitter, FString::Printf(TEXT("%sVersionData[%d].%s"), bDelete ? TEXT("del ") : TEXT(""), Index, bDelete ? *Line.Mid(4).TrimStart() : *Line), OutError))
	{
		OutError.ReplaceInline(*FString::Printf(TEXT("VersionData[%d]."), Index), TEXT(""));
		return false;
	}
	// The target, space and spawn mode are a part of the compiled code
	Data->GraphSource->MarkNotSynchronized(TEXT("Claireon script"));
	return true;
}

bool FClaireonNiagaraScript::RunObjectValue(const FPlace& Place, const FString& Line, FString& OutError)
{
	FString Name;
	FString Value;
	const bool bSplit = !Line.StartsWith(TEXT("del ")) && Line.Split(TEXT("="), &Name, &Value);
	const FStructProperty* Property = bSplit ? FindFProperty<FStructProperty>(Place.Object->GetClass(), *Name.TrimEnd()) : nullptr;
	const UScriptStruct* Struct = Property ? Property->Struct.Get() : nullptr;
	Value.TrimStartAndEndInline();
	Place.Object->Modify();
	bool bOk = true;
	if (Struct == FNiagaraVariableAttributeBinding::StaticStruct())
	{
		const UNiagaraRendererProperties* Renderer = Cast<UNiagaraRendererProperties>(Place.Object);
		const FVersionedNiagaraEmitter Owner = HandleOf(Place.Emitter)->GetInstance();
		Property->ContainerPtrToValuePtr<FNiagaraVariableAttributeBinding>(Place.Object)->SetValue(FName(*Value), Owner, Renderer ? Renderer->GetCurrentSourceMode() : ENiagaraRendererSourceDataMode::Particles);
	}
	else if (Struct == FNiagaraUserParameterBinding::StaticStruct())
	{
		FNiagaraUserParameterBinding* Binding = Property->ContainerPtrToValuePtr<FNiagaraUserParameterBinding>(Place.Object);
		TArray<FNiagaraVariable> Parameters;
		System->GetExposedParameters().GetUserParameters(Parameters);
		const FNiagaraVariable* User = Parameters.FindByPredicate([&](const FNiagaraVariable& Each) { return Value.Equals(TEXT("User.") + Each.GetName().ToString(), ESearchCase::IgnoreCase); });
		const bool bNone = Value.IsEmpty() || Value == TEXT("None");
		bOk = bNone || User;
		OutError = FString::Printf(TEXT("parameter '%s' not found"), *Value);
		if (bOk)
		{
			Binding->Parameter = FNiagaraVariable(User ? User->GetType() : Binding->Parameter.GetType(), bNone ? NAME_None : FName(*Value));
		}
	}
	else if (Struct && Struct->IsChildOf(FNiagaraParameterBinding::StaticStruct()))
	{
		FNiagaraParameterBinding* Binding = Property->ContainerPtrToValuePtr<FNiagaraParameterBinding>(Place.Object);
		const FNiagaraTypeDefinition Type = Binding->GetDefaultAliasedParameter().GetType();
		if (Value == TEXT("None"))
		{
			Binding->SetToDefault();
		}
		else if (Binding->HasDefaultValueEditorOnly() && (Value.IsNumeric() || !Value.Contains(TEXT("."))))
		{
			FNiagaraVariable Number(Type, NAME_None);
			bOk = ParseValue(Value, Number, OutError);
			if (bOk)
			{
				Binding->SetToDefault();
				Binding->AliasedParameter.SetName(NAME_None);
				Binding->ResolvedParameter.SetName(NAME_None);
				Binding->SetDefaultValueEditorOnly(Number.GetData());
			}
		}
		else
		{
			const TSet<FNiagaraVariableBase> Known = KnownParameters(Place);
			const FNiagaraVariableBase* Found = nullptr;
			for (const FNiagaraVariableBase& Each : Known)
			{
				Found = Each.GetName() == FName(*Value) ? &Each : Found;
			}
			bOk = Found || (Type.IsValid() && Value.Contains(TEXT(".")) && !Value.StartsWith(TEXT("User.")));
			OutError = FString::Printf(TEXT("parameter '%s' not found"), *Value);
			if (bOk)
			{
				Binding->AliasedParameter = FNiagaraVariableBase(Found ? Found->GetType() : Type, FName(*Value));
				Binding->ResolvedParameter = Binding->AliasedParameter;
				const FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
				if (Handle && Value.StartsWith(TEXT("Emitter.")))
				{
					Binding->ResolvedParameter.SetName(FName(Handle->GetInstance().Emitter->GetUniqueEmitterName() + Value.Mid(7)));
				}
			}
		}
	}
	else if (Struct == FRichCurve::StaticStruct())
	{
		FRichCurve Curve = *Property->ContainerPtrToValuePtr<FRichCurve>(Place.Object);
		bOk = ParseKeys(Value, Curve, OutError);
		if (bOk)
		{
			*Property->ContainerPtrToValuePtr<FRichCurve>(Place.Object) = Curve;
		}
	}
	else if (const FObjectProperty* Link = bSplit && Value.StartsWith(TEXT("#")) ? FindFProperty<FObjectProperty>(Place.Object->GetClass(), *Name.TrimEnd()) : nullptr)
	{
		FPlace Part;
		bOk = FindId(Value.Mid(1), &Place, Part, OutError);
		if (!bOk && bFromOther)
		{
			Later.Emplace(Place, Line);
			return true;
		}
		if (bOk && (!Part.Object || !Part.Object->IsA(Link->PropertyClass)))
		{
			bOk = false;
			OutError = FString::Printf(TEXT("'%s' takes a %s of the emitter"), *Name.TrimEnd(), *Link->PropertyClass->GetName());
		}
		if (bOk)
		{
			Link->SetObjectPropertyValue_InContainer(Place.Object, Part.Object);
			FPropertyChangedEvent Event(const_cast<FObjectProperty*>(Link));
			Place.Object->PostEditChangeProperty(Event);
		}
	}
	else
	{
		bOk = FClaireonPropertyText::Apply(Place.Object, Line, OutError);
		Property = nullptr;
	}
	if (bOk && Property)
	{
		FPropertyChangedEvent Event(const_cast<FStructProperty*>(Property));
		Place.Object->PostEditChangeProperty(Event);
	}
	if (UNiagaraDataInterfaceCurveBase* Curve = Cast<UNiagaraDataInterfaceCurveBase>(Place.Object))
	{
		Curve->UpdateLUT();
	}
	return bOk;
}

bool FClaireonNiagaraScript::RunUserValue(const FString& Name, const FString& Value, FString& OutError)
{
	FString Plain;
	FString TypeName;
	SplitName(Name, Plain, TypeName);
	FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
	TArray<FNiagaraVariable> Parameters;
	Store.GetUserParameters(Parameters);
	const FNiagaraVariable* Old = Parameters.FindByPredicate([&](const FNiagaraVariable& Each) { return Plain.Equals(TEXT("User.") + Each.GetName().ToString(), ESearchCase::IgnoreCase); });
	FNiagaraTypeDefinition Type;
	if (!TypeName.IsEmpty() && !ParseType(TypeName, Type, OutError))
	{
		return false;
	}
	if (!Old && TypeName.IsEmpty())
	{
		OutError = FString::Printf(TEXT("there is no parameter '%s', a new one has a type: '%s:float = 1'"), *Plain, *Plain);
		return false;
	}
	if (Old && !TypeName.IsEmpty() && Old->GetType() != Type)
	{
		OutError = FString::Printf(TEXT("'%s' is %s. To change the type, remove it first: 'del %s'"), *Plain, *TypeText(Old->GetType()), *Plain);
		return false;
	}
	FNiagaraVariable Parameter(Old ? Old->GetType() : Type, Old ? FName(TEXT("User.") + Old->GetName().ToString()) : FName(*Plain));
	if (Parameter.GetType().IsDataInterface())
	{
		OutError = FString::Printf(TEXT("a data interface is '%s <- %s'"), *Plain, *Parameter.GetType().GetClass()->GetName());
		return false;
	}
	UObject* Object = nullptr;
	if (Parameter.GetType().IsUObject())
	{
		const FString Path = Value.TrimQuotes();
		UClass* Class = Parameter.GetType().GetClass();
		Object = Path == TEXT("None") ? nullptr : StaticLoadObject(Class, nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Object && Path != TEXT("None"))
		{
			OutError = FString::Printf(TEXT("'%s' is not a %s asset"), *Path, *Class->GetName());
			return false;
		}
	}
	else if (!ParseValue(Value, Parameter, OutError))
	{
		return false;
	}
	if (!Old)
	{
		Store.AddParameter(Parameter, /*bInitialize=*/true);
	}
	if (Parameter.GetType().IsUObject())
	{
		Store.SetUObject(Object, Parameter);
	}
	else if (Parameter.GetType() == FNiagaraTypeDefinition::GetPositionDef())
	{
		Store.SetPositionParameterValue(FVector(Parameter.GetValue<FNiagaraPosition>()), Parameter.GetName(), true);
	}
	else
	{
		Store.SetParameterData(Parameter.GetData(), Parameter, true);
	}
	return true;
}

bool FClaireonNiagaraScript::RunUserLink(const FString& Name, const FString& Class, FPlace& Out, FString& OutError)
{
	FString Plain;
	FString TypeName;
	SplitName(Name, Plain, TypeName);
	UClass* Type = FindFirstObject<UClass>(*Class, EFindFirstObjectOptions::NativeFirst);
	if (!Plain.StartsWith(TEXT("User.")) || !Type || !Type->IsChildOf<UNiagaraDataInterface>() || Type->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = FString::Printf(TEXT("'%s <- %s': a user parameter with a data interface is 'User.Name <- NiagaraDataInterfaceCurve'"), *Name, *Class);
		return false;
	}
	FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
	TArray<FNiagaraVariable> Parameters;
	Store.GetUserParameters(Parameters);
	const FNiagaraVariable* Old = Parameters.FindByPredicate([&](const FNiagaraVariable& Each) { return Plain == TEXT("User.") + Each.GetName().ToString(); });
	if (Old && Old->GetType().GetClass() != Type)
	{
		OutError = FString::Printf(TEXT("'%s' is %s. To change the type, remove it first: 'del %s'"), *Plain, *TypeText(Old->GetType()), *Plain);
		return false;
	}
	const FNiagaraVariable Parameter{ FNiagaraTypeDefinition(Type), FName(*Plain) };
	UNiagaraDataInterface* Data = Old ? Store.GetDataInterface(Parameter) : nullptr;
	if (!Data)
	{
		Store.AddParameter(Parameter, /*bInitialize=*/true);
		Data = Store.GetDataInterface(Parameter);
	}
	if (!Data)
	{
		Data = NewObject<UNiagaraDataInterface>(System, Type, NAME_None, RF_Transactional | RF_Public);
		Store.SetDataInterface(Data, Parameter);
	}
	Out.Kind = EKind::Object;
	Out.Object = Data;
	return true;
}

bool FClaireonNiagaraScript::FindInput(const FPlace& Place, const FString& Name, FInput& Out, FString& OutError)
{
	FString Plain;
	FString TypeName;
	SplitName(Name, Plain, TypeName);
	const auto Find = [&]
	{
		for (const FInput& Input : InputsOf(Place))
		{
			if (Input.Name().TrimEnd().Equals(Plain, ESearchCase::IgnoreCase))
			{
				Out = Input;
				return true;
			}
		}
		return false;
	};
	if (Find())
	{
		Touched.Emplace(Place, Out.Name());
		return true;
	}
	UNiagaraNodeAssignment* Assignment = Cast<UNiagaraNodeAssignment>(Place.Call);
	if (!Assignment)
	{
		TArray<FString> Known;
		for (const FInput& Input : InputsOf(Place))
		{
			if (!Input.bHidden)
			{
				Known.Add(Input.Name());
			}
		}
		OutError = FString::Printf(TEXT("'%s' has no input '%s', it has: %s"), *Place.Call->GetFunctionName(), *Plain, *FString::Join(Known, TEXT(", ")));
		return false;
	}
	// SetParameters gets a new parameter
	FNiagaraTypeDefinition Type;
	if (TypeName.IsEmpty())
	{
		const FNiagaraVariable* Common = FNiagaraConstants::GetCommonParticleAttributes().FindByPredicate([&](const FNiagaraVariable& Each) { return Each.GetName() == FName(*Plain); });
		if (!Common)
		{
			OutError = FString::Printf(TEXT("a new parameter has a type: '%s:float = 1'"), *Plain);
			return false;
		}
		Type = Common->GetType();
	}
	else if (!ParseType(TypeName, Type, OutError))
	{
		return false;
	}
	if (!Plain.Contains(TEXT(".")))
	{
		OutError = FString::Printf(TEXT("'%s' has no namespace, write 'Particles.%s'"), *Plain, *Plain);
		return false;
	}
	const FNiagaraVariable Target(Type, FName(*Plain));
	Assignment->AddParameter(Target, FNiagaraConstants::GetAttributeDefaultValue(Target));
	Changed();
	OutError = FString::Printf(TEXT("'%s' was not added"), *Plain);
	return Find();
}

bool FClaireonNiagaraScript::RunInput(const FPlace& Place, const FString& Name, const FString& Value, FString& OutError)
{
	FInput Input;
	if (!FindInput(Place, Name, Input, OutError))
	{
		return false;
	}
	const FNiagaraTypeDefinition& Type = Input.Variable.GetType();
	if (Type.IsDataInterface())
	{
		OutError = FString::Printf(TEXT("'%s' is a data interface: '%s <- %s'"), *Input.Name(), *Input.Name(), *Type.GetClass()->GetName());
		return false;
	}
	if (Type.IsUObject())
	{
		const FString Path = Value.TrimQuotes();
		UObject* Object = Path == TEXT("None") ? nullptr : StaticLoadObject(Type.GetClass(), nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Object && Path != TEXT("None"))
		{
			OutError = FString::Printf(TEXT("'%s' is not a %s asset"), *Path, *Type.GetClass()->GetName());
			return false;
		}
		UEdGraphPin& Pin = FreshPin(Place, Input);
		FNiagaraStackGraphUtilities::SetObjectAssetValueForFunctionInput(Pin, Type.GetClass(), Pin.PinName.ToString(), Object);
		Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
		Changed();
		return true;
	}
	FNiagaraVariable Parsed(Type, Input.Variable.GetName());
	if (!ParseValue(Value, Parsed, OutError))
	{
		OutError = Input.Name() + TEXT(": ") + OutError;
		return false;
	}
	return SetLiteral(Place, Input, Parsed, OutError);
}

bool FClaireonNiagaraScript::SetLiteral(const FPlace& Place, const FInput& Input, const FNiagaraVariable& Value, FString& OutError)
{
	if (IsStored(Place, Input))
	{
		ClearInput(Place, Input);
		const FNiagaraVariable Name = StoredName(Place, Input);
		for (UNiagaraScript* Script : ScriptsOf(Place))
		{
			Script->RapidIterationParameters.SetParameterData(Value.GetData(), Name, true);
		}
		Changed();
		return true;
	}
	FString Text;
	if (!GetDefault<UEdGraphSchema_Niagara>()->TryGetPinDefaultValueFromNiagaraVariable(Value, Text))
	{
		OutError = FString::Printf(TEXT("a value of %s cannot be written to '%s'"), *TypeText(Value.GetType()), *Input.Name());
		return false;
	}
	UEdGraphPin& Pin = Input.Switch ? *Input.Switch : FreshPin(Place, Input);
	Pin.Modify();
	if (Input.Switch)
	{
		Pin.BreakAllPinLinks();
	}
	Pin.DefaultValue = Text;
	if (Input.Switch)
	{
		Place.Call->RefreshFromExternalChanges();
		FNiagaraStackGraphUtilities::SynchronizeReferencingMapPinsWithFunctionCall(*Place.Call);
	}
	Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
	Changed();
	return true;
}

TSet<FNiagaraVariableBase> FClaireonNiagaraScript::KnownParameters(const FPlace& Place) const
{
	TSet<FNiagaraVariableBase> Out;
	TArray<FNiagaraVariable> Parameters;
	System->GetExposedParameters().GetUserParameters(Parameters);
	for (FNiagaraVariable& Parameter : Parameters)
	{
		FNiagaraUserRedirectionParameterStore::MakeUserVariable(Parameter);
		Out.Add(Parameter);
	}
	for (const FNiagaraVariable& Constant : FNiagaraConstants::GetEngineConstants())
	{
		Out.Add(Constant);
	}
	for (const FNiagaraVariable& Attribute : FNiagaraConstants::GetCommonParticleAttributes())
	{
		Out.Add(Attribute);
	}
	if (const UNiagaraGraph* Graph = GraphOf(Place))
	{
		for (const TPair<FNiagaraVariable, TObjectPtr<UNiagaraScriptVariable>>& Pair : Graph->GetAllMetaData())
		{
			Out.Add(Pair.Key);
		}
	}
	return Out;
}

bool FClaireonNiagaraScript::RunLink(const FPlace& Place, const FString& Line, FPlace& Out, FString& OutError)
{
	FString Name;
	FString From;
	Line.Split(TEXT("<-"), &Name, &From);
	Name.TrimStartAndEndInline();
	From.TrimStartAndEndInline();
	++ValuesSet;
	if (Name.StartsWith(TEXT("Default.")) && (Place.Kind == EKind::System || Place.Kind == EKind::Emitter))
	{
		Out = Place;
		return RunDefault(Place, Name, From, /*bBinding=*/true, OutError);
	}
	if (Place.Kind == EKind::System)
	{
		return RunUserLink(Name, From, Out, OutError);
	}
	if (Place.Kind != EKind::Call)
	{
		OutError = TEXT("only an input of a module can be linked, a binding of a renderer is 'ColorBinding = Particles.Color'");
		return false;
	}
	FInput Input;
	if (!FindInput(Place, Name, Input, OutError))
	{
		return false;
	}
	if (Input.Switch)
	{
		OutError = FString::Printf(TEXT("'%s' is a static switch, it takes a value only"), *Input.Name());
		return false;
	}
	Out = Place;
	const FNiagaraTypeDefinition& Type = Input.Variable.GetType();
	const UEdGraphPin* Old = OverridePin(Place, Input);
	UEdGraphNode* OldNode = Old && Old->LinkedTo.Num() == 1 ? Old->LinkedTo[0]->GetOwningNode() : nullptr;

	if (From.StartsWith(TEXT("hlsl"), ESearchCase::IgnoreCase) && From.Contains(TEXT("\"")))
	{
		const FString Code = From.Mid(4).TrimStartAndEnd().TrimQuotes().Replace(TEXT("\\n"), TEXT("\n"));
		Out.bDynamic = true;
		const bool bOk = AddExpression(FreshPin(Place, Input), Code, Out.Call, OutError);
		Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
		Changed();
		return bOk;
	}

	FString Word = From;
	FString Id;
	From.Split(TEXT("#"), &Word, &Id);
	Word.TrimEndInline();
	if (Type.IsDataInterface() && !Word.Contains(TEXT(".")))
	{
		UClass* Class = FindFirstObject<UClass>(*Word, EFindFirstObjectOptions::NativeFirst);
		if (Class && Class->IsChildOf<UNiagaraDataInterface>())
		{
			if (!Class->IsChildOf(Type.GetClass()) || Class->HasAnyClassFlags(CLASS_Abstract))
			{
				OutError = FString::Printf(TEXT("'%s' takes %s"), *Input.Name(), *Type.GetClass()->GetName());
				return false;
			}
			const FObjectProperty* Property = FindFProperty<FObjectProperty>(UNiagaraNodeInput::StaticClass(), TEXT("DataInterface"));
			UObject* Data = OldNode && OldNode->IsA<UNiagaraNodeInput>() ? Property->GetObjectPropertyValue_InContainer(OldNode) : nullptr;
			if (!Data || Data->GetClass() != Class)
			{
				UNiagaraDataInterface* Made = nullptr;
				UEdGraphPin& Pin = FreshPin(Place, Input);
				FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(Pin, Class, Pin.PinName.ToString(), Made);
				Data = Made;
				Changed();
			}
			Out.Kind = EKind::Object;
			Out.Object = Data;
			Out.Call = nullptr;
			Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
			return Data != nullptr;
		}
	}

	if (Word.Contains(TEXT(".")) && !Word.StartsWith(TEXT("/")))
	{
		const TSet<FNiagaraVariableBase> Known = KnownParameters(Place);
		bool bName = false;
		bool bType = false;
		FNiagaraTypeDefinition Linked = Type;
		FString Wrong;
		for (const FNiagaraVariableBase& Each : Known)
		{
			if (Each.GetName() == FName(*Word))
			{
				bName = true;
				bType |= Fits(Each.GetType(), Type);
				Linked = Type == FNiagaraTypeDefinition::GetPositionDef() ? Each.GetType() : Type;
				Wrong = TypeText(Each.GetType());
			}
		}
		if (bName ? !bType : Word.StartsWith(TEXT("User.")))
		{
			OutError = bName ? FString::Printf(TEXT("'%s' is %s, '%s' takes %s"), *Word, *Wrong, *Input.Name(), *TypeText(Type)) : FString::Printf(TEXT("parameter '%s' not found"), *Word);
			return false;
		}
		Out.Call = nullptr;
		Out.Kind = EKind::Stack;
		if (OldNode && !OldNode->IsA<UNiagaraNodeFunctionCall>() && !OldNode->IsA<UNiagaraNodeInput>() && Old->LinkedTo[0]->PinName == FName(*Word))
		{
			return true;
		}
		UNiagaraGraph* Graph = GraphOf(Place);
		const bool bHadDefault = Graph->GetScriptVariable(FName(*Word)) != nullptr;
		FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(FreshPin(Place, Input), FNiagaraVariableBase(Linked, FName(*Word)), Known);
		UNiagaraScriptVariable* Fresh = bHadDefault ? nullptr : Graph->GetScriptVariable(FName(*Word));
		if (Fresh && bFromOther)
		{
			// The engine asks that a new parameter is set before, the other asset had no such rule or it has a 'Default.' line
			Graph->GetAllMetaData().Remove(Fresh->Variable);
		}
		Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
		Changed();
		return true;
	}

	UNiagaraNodeFunctionCall* Same = Cast<UNiagaraNodeFunctionCall>(OldNode);
	if (Same && !Same->IsA<UNiagaraNodeCustomHlsl>() && (ScriptText(Same->FunctionScript).Equals(Word, ESearchCase::IgnoreCase) || (Same->FunctionScript && Same->FunctionScript->GetName().Equals(FPackageName::GetShortName(Word), ESearchCase::IgnoreCase))))
	{
		Out.Call = Same;
		Out.Id = Same->NodeGuid;
		Out.bDynamic = true;
		return true;
	}
	UNiagaraScript* Script = FindScript(Word, ENiagaraScriptUsage::DynamicInput, OutError);
	if (!Script)
	{
		return false;
	}
	const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Script->GetLatestSource());
	const UNiagaraNodeOutput* Result = Source && Source->NodeGraph ? Source->NodeGraph->FindEquivalentOutputNode(ENiagaraScriptUsage::DynamicInput, FGuid()) : nullptr;
	if (!Result || Result->Outputs.Num() == 0 || !Fits(Result->Outputs[0].GetType(), Type))
	{
		OutError = FString::Printf(TEXT("'%s' gives %s, '%s' takes %s"), *Script->GetName(), Result && Result->Outputs.Num() > 0 ? *TypeText(Result->Outputs[0].GetType()) : TEXT("nothing"), *Input.Name(), *TypeText(Type));
		return false;
	}
	UNiagaraNodeFunctionCall* Dynamic = nullptr;
	FNiagaraStackGraphUtilities::SetDynamicInputForFunctionInput(FreshPin(Place, Input), Script, Dynamic);
	Out.Call = Dynamic;
	Out.Id = Dynamic->NodeGuid;
	Out.bDynamic = true;
	Place.Call->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
	Changed();
	return true;
}

bool FClaireonNiagaraScript::AddExpression(UEdGraphPin& Pin, const FString& Code, UNiagaraNodeFunctionCall*& OutCall, FString& OutError)
{
	UNiagaraNode* Override = CastChecked<UNiagaraNode>(Pin.GetOwningNode());
	const UEdGraphPin* In = FindParameterMapInputPin(*Override);
	UEdGraphPin* Before = In && In->LinkedTo.Num() == 1 ? In->LinkedTo[0] : nullptr;
	FGraphNodeCreator<UNiagaraNodeCustomHlsl> Creator(*Override->GetGraph());
	UNiagaraNodeCustomHlsl* Node = Creator.CreateNode();
	Node->ScriptUsage = ENiagaraScriptUsage::DynamicInput;
	Node->Signature.Inputs.Add(FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("Map")));
	Node->Signature.Outputs.Add(FNiagaraVariable(UEdGraphSchema_Niagara::PinToTypeDefinition(&Pin), TEXT("CustomHLSLOutput")));
	FindFProperty<FStrProperty>(UNiagaraNodeCustomHlsl::StaticClass(), TEXT("CustomHlsl"))->SetValue_InContainer(Node, Code);
	Creator.Finalize();
	UEdGraphPin* Map = FindParameterMapInputPin(*Node);
	UEdGraphPin** Result = Node->Pins.FindByPredicate([](const UEdGraphPin* Each) { return Each->Direction == EGPD_Output && Each->PinName == TEXT("CustomHLSLOutput"); });
	OutCall = Node;
	if (!Before || !Map || !Result)
	{
		OutError = TEXT("the expression was not added");
		return false;
	}
	Map->MakeLinkTo(Before);
	(*Result)->MakeLinkTo(&Pin);
	return true;
}

UNiagaraScript* FClaireonNiagaraScript::FindScript(const FString& Name, ENiagaraScriptUsage Usage, FString& OutError) const
{
	TArray<UNiagaraScript*> Found;
	TArray<UNiagaraScript*> Own;
	for (const TObjectPtr<UNiagaraScript>& Script : System->ScratchPadScripts)
	{
		Own.Add(Script);
	}
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		const FVersionedNiagaraEmitterData* Data = StatelessOf(Handle) ? nullptr : Handle.GetEmitterData();
		for (const UNiagaraScratchPadContainer* Pad : Data ? TArray<const UNiagaraScratchPadContainer*>{ Data->ScratchPads, Data->ParentScratchPads } : TArray<const UNiagaraScratchPadContainer*>())
		{
			for (const TObjectPtr<UNiagaraScript>& Script : Pad ? Pad->Scripts : TArray<TObjectPtr<UNiagaraScript>>())
			{
				Own.Add(Script);
			}
		}
	}
	for (UNiagaraScript* Script : Own)
	{
		if (Script && Script->GetName().Equals(Name, ESearchCase::IgnoreCase))
		{
			Found.Add(Script);
			break;
		}
	}
	if (Found.Num() == 0 && Name.StartsWith(TEXT("/")))
	{
		if (UNiagaraScript* Script = LoadObject<UNiagaraScript>(nullptr, *Name, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			Found.Add(Script);
		}
	}
	else if (Found.Num() == 0)
	{
		TArray<FSoftObjectPath> Same;
		ScriptPaths().MultiFind(Name.ToLower(), Same);
		for (const FSoftObjectPath& Path : Same)
		{
			if (UNiagaraScript* Script = Cast<UNiagaraScript>(Path.TryLoad()))
			{
				Found.Add(Script);
			}
		}
	}
	const int32 Any = Found.Num();
	Found.RemoveAll([Usage](const UNiagaraScript* Script) { return Script->GetUsage() != Usage; });
	const auto IsOld = [](const UNiagaraScript* Script) { return Script->GetLatestScriptData()->bDeprecated || Script->GetLatestScriptData()->LibraryVisibility == ENiagaraScriptLibraryVisibility::Hidden; };
	if (Found.ContainsByPredicate([&](const UNiagaraScript* Script) { return !IsOld(Script); }))
	{
		Found.RemoveAll(IsOld);
	}
	if (Found.Num() == 1)
	{
		return Found[0];
	}
	const TCHAR* Kind = Usage == ENiagaraScriptUsage::Module ? TEXT("module") : TEXT("dynamic input");
	TArray<FString> Hints;
	if (Found.Num() > 1)
	{
		for (const UNiagaraScript* Script : Found)
		{
			Hints.Add(Script->GetOutermost()->GetName());
		}
		OutError = FString::Printf(TEXT("there are several '%s', write the path: %s"), *Name, *FString::Join(Hints, TEXT(", ")));
		return nullptr;
	}
	for (const TPair<FString, FSoftObjectPath>& Pair : ScriptPaths())
	{
		if (Hints.Num() < 6 && Pair.Key.Contains(Name))
		{
			Hints.Add(Pair.Value.GetAssetName());
		}
	}
	OutError = FString::Printf(TEXT("'%s' is not a %s%s"), *Name, Kind, Any > 0 ? TEXT(", it has another usage") : Hints.Num() > 0 ? *(TEXT(", similar: ") + FString::Join(Hints, TEXT(", "))) : bFromOther ? TEXT(", a scratch script of another system has to be copied in the editor first") : TEXT(""));
	return nullptr;
}

bool FClaireonNiagaraScript::Remove(const FString& Text, FString& OutError)
{
	FPlace Place;
	if (!FindId(Text, nullptr, Place, OutError))
	{
		return false;
	}
	if (Place.bDynamic)
	{
		OutError = TEXT("a dynamic input goes away with its input: 'del Input' under the module");
		return false;
	}
	const FNiagaraEmitterHandle* Handle = HandleOf(Place.Emitter);
	const FVersionedNiagaraEmitter Owner = Handle ? Handle->GetInstance() : FVersionedNiagaraEmitter();
	const auto RemoveCall = [this](const FPlace& Call)
	{
		TArray<FPlace> Parts = { Call };
		AddNested(Call, Parts);
		for (const FPlace& Part : Parts)
		{
			RemoveStored(Part, Part.Call->GetFunctionName() + TEXT("."));
		}
		TakeOut(Call.Call);
		RemoveBehind(Call.Call);
	};
	if (Place.Kind == EKind::Emitter)
	{
		System->RemoveEmitterHandle(FNiagaraEmitterHandle(*Handle));
	}
	else if (Place.Kind == EKind::Call)
	{
		RemoveCall(Place);
		if (UNiagaraNodeOutput* Output = OutputOf(Place))
		{
			Output->MarkNodeRequiresSynchronization(TEXT("Claireon script"), true);
		}
	}
	else if (Place.Kind == EKind::Renderer)
	{
		Owner.Emitter->RemoveRenderer(CastChecked<UNiagaraRendererProperties>(Place.Object), Owner.Version);
	}
	else
	{
		if (UNiagaraNodeOutput* Output = OutputOf(Place))
		{
			RemoveBehind(Output);
		}
		if (Place.Kind == EKind::Event)
		{
			Owner.Emitter->RemoveEventHandlerByUsageId(Place.UsageId, Owner.Version);
		}
		else
		{
			Owner.Emitter->RemoveSimulationStage(CastChecked<UNiagaraSimulationStageBase>(Place.Object), Owner.Version);
		}
		DataOf(Place.Emitter)->GraphSource->MarkNotSynchronized(TEXT("Claireon script"));
	}
	Changed();
	++Removed;
	return true;
}
