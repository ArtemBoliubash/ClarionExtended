// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"
#include "NiagaraTypes.h"
#include "Tools/ClaireonTreeText.h"
#include "UObject/StrongObjectPtr.h"

class UEdGraphPin;
class UNiagaraGraph;
class UNiagaraNode;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraScript;
class UNiagaraSystem;
struct FNiagaraEmitterHandle;
struct FNiagaraEventScriptProperties;
struct FRichCurve;
struct FVersionedNiagaraEmitterData;

/** Niagara System as indented text, read and edited in the same form */
class FClaireonNiagaraScript
{
public:
	explicit FClaireonNiagaraScript(UNiagaraSystem* InSystem);

	/** Copy with the same ids that a script can be checked on */
	static UNiagaraSystem* MakeCopy(const UNiagaraSystem* Original);

	/** The system, changed values only or with every visible input */
	FString Write(bool bDefaults) const;
	/** Runs the script, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** Asks for a compile and tells the open editor about the changes */
	void Finish();
	/** Waits for the compile, empty when there are no errors */
	FString CompileErrors() const;
	/** What the script did and the ids of new parts */
	FString Report() const;

private:
	enum class EKind : uint8
	{
		System,
		Emitter,
		Stack,
		Event,
		Stage,
		Call,
		Renderer,
		Object
	};
	/** A part of the system that lines can be nested under */
	struct FPlace
	{
		EKind Kind = EKind::System;
		FGuid Id;
		/** Handle id, not valid in a stack of the system */
		FGuid Emitter;
		ENiagaraScriptUsage Usage = ENiagaraScriptUsage::SystemUpdateScript;
		FGuid UsageId;
		/** Module or dynamic input */
		UNiagaraNodeFunctionCall* Call = nullptr;
		/** Renderer, simulation stage or data interface */
		UObject* Object = nullptr;
		bool bDynamic = false;
	};
	/** An input of a module, the name starts with 'Module.' unless it is a static switch */
	struct FInput
	{
		FNiagaraVariable Variable;
		UEdGraphPin* Switch = nullptr;
		bool bHidden = false;

		FString Name() const;
	};

	const TArray<FPlace>& All() const;
	void Changed() { bStale = true; }
	bool FindId(const FString& Text, const FPlace* Near, FPlace& Out, FString& OutError) const;
	FString ShortId(const FPlace& Place) const;
	FNiagaraEmitterHandle* HandleOf(const FGuid& Emitter) const;
	FVersionedNiagaraEmitterData* DataOf(const FGuid& Emitter) const;
	/** Emitter that has no graphs, null for a usual one */
	static UObject* StatelessOf(const FNiagaraEmitterHandle& Handle);
	FNiagaraEventScriptProperties* EventOf(const FPlace& Place) const;
	UNiagaraGraph* GraphOf(const FPlace& Place) const;
	UNiagaraNodeOutput* OutputOf(const FPlace& Place) const;
	TArray<UNiagaraNodeFunctionCall*> CallsOf(const FPlace& Stack) const;
	void AddCalls(const FPlace& Stack, TArray<FPlace>& Out) const;
	void AddNested(const FPlace& Call, TArray<FPlace>& Out) const;

	TArray<FInput> InputsOf(const FPlace& Place) const;
	/** Scripts that keep the value of an input as a parameter, the first is the one to read */
	TArray<UNiagaraScript*> ScriptsOf(const FPlace& Place) const;
	FNiagaraVariable StoredName(const FPlace& Place, const FInput& Input) const;
	static UEdGraphPin* OverridePin(const FPlace& Place, const FInput& Input);
	static UNiagaraNode* OverrideNode(UNiagaraNodeFunctionCall* Call);
	static bool IsStored(const FPlace& Place, const FInput& Input);
	/** Value without a link, false when the module takes it from somewhere else */
	bool ReadValue(const FPlace& Place, const FInput& Input, FNiagaraVariable& Out) const;
	/** Pin of the module graph with the default of an input */
	static const UEdGraphPin* DefaultPin(const UNiagaraGraph& Graph, const FName& Name);
	static bool ReadDefault(const FPlace& Place, const FInput& Input, FNiagaraVariable& Out, FString& OutLink);

	void WriteStack(const FPlace& Stack, const FString& Indent, FString& Out) const;
	void WriteCall(const FPlace& Place, const FString& Indent, FString& Out) const;
	void WriteInput(const FPlace& Place, const FInput& Input, const FString& Indent, FString& Out) const;
	void WriteEmitter(const FNiagaraEmitterHandle& Handle, FString& Out) const;
	void WriteUserParameters(FString& Out) const;
	FString WriteObject(const UObject* Object, const FString& Indent) const;
	/** Lines of a binding whose text is only good in this editor session become comments */
	static FString WithoutTypeIndex(const FString& Text);
	FString ScriptText(const UNiagaraScript* Script) const;
	static FString TypeText(const FNiagaraTypeDefinition& Type);
	/** Whether a value of From can go into an input of To, a vector can go into a position */
	static bool Fits(const FNiagaraTypeDefinition& From, const FNiagaraTypeDefinition& To);
	static FString ValueText(const FNiagaraVariable& Value);
	static FString KeysText(const FRichCurve& Curve);

	bool RunNodeLine(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& OutError);
	bool RunValue(const FPlace& Place, const FString& Line, FString& OutError);
	bool RunLink(const FPlace& Place, const FString& Line, FPlace& Out, FString& OutError);
	bool RunInput(const FPlace& Place, const FString& Name, const FString& Value, FString& OutError);
	bool RunUserValue(const FString& Name, const FString& Value, FString& OutError);
	bool RunUserLink(const FString& Name, const FString& Class, FPlace& Out, FString& OutError);
	bool RunEmitterValue(const FPlace& Place, const FString& Line, FString& OutError);
	bool RunObjectValue(const FPlace& Place, const FString& Line, FString& OutError);
	bool Remove(const FString& Text, FString& OutError);

	bool AddEmitter(const FClaireonTreeText::FNodeLine& Line, FPlace& Out, FString& OutError);
	bool AddModule(const FClaireonTreeText::FNodeLine& Line, const FPlace& Stack, FPlace& Out, FString& OutError);
	bool AddPart(const FClaireonTreeText::FNodeLine& Line, const FPlace& Emitter, FPlace& Out, FString& OutError);
	bool MoveModule(const FPlace& Place, const FPlace* Stack, int32 Index, FString& OutError);
	/** An output and an input node for a new event handler or simulation stage */
	static void AddStackNodes(UNiagaraGraph* Graph, ENiagaraScriptUsage Usage, const FGuid& UsageId);
	/** Makes an input ready for a new link */
	UEdGraphPin& FreshPin(const FPlace& Place, const FInput& Input);
	bool SetLiteral(const FPlace& Place, const FInput& Input, const FNiagaraVariable& Value, FString& OutError);
	bool AddExpression(UEdGraphPin& Pin, const FString& Code, UNiagaraNodeFunctionCall*& OutCall, FString& OutError);
	void ClearInput(const FPlace& Place, const FInput& Input);
	/** Takes away the nodes that feed an override pin */
	void RemoveSource(const FPlace& Place, UEdGraphPin* Pin);
	void RemoveStored(const FPlace& Place, const FString& Prefix);
	/** First pins of the nodes of a module, the chain is closed without them */
	static TArray<UEdGraphPin*> TakeOut(UNiagaraNode* Node);
	static void PutIn(UNiagaraNode* Node, const TArray<UEdGraphPin*>& Starts, UEdGraphPin* Before);
	static void RemoveBehind(UNiagaraNode* Last);

	bool FindInput(const FPlace& Place, const FString& Name, FInput& Out, FString& OutError);
	UNiagaraScript* FindScript(const FString& Name, ENiagaraScriptUsage Usage, FString& OutError) const;
	const TMultiMap<FString, FSoftObjectPath>& ScriptPaths() const;
	TSet<FNiagaraVariableBase> KnownParameters(const FPlace& Place) const;
	static bool ParseType(const FString& Text, FNiagaraTypeDefinition& Out, FString& OutError);
	/** 'Default.Particles.Heat:float = 1', the value of a parameter nothing has set. Lines of the parameters that are named in Out after From */
	void WriteDefaults(const FPlace& Owner, const FString& Indent, int32 From, FString& Out) const;
	bool RunDefault(const FPlace& Owner, const FString& Name, const FString& Value, bool bBinding, FString& OutError);
	bool RunVersion(const FPlace& Place, const FString& Value, FString& OutError);
	static bool ParseValue(const FString& Text, FNiagaraVariable& InOut, FString& OutError);
	static bool ParseKeys(const FString& Text, FRichCurve& Out, FString& OutError);
	static bool FindStack(const FString& Name, ENiagaraScriptUsage& Out);
	/** 'Name:type' */
	static void SplitName(const FString& Text, FString& OutName, FString& OutType);

	UNiagaraSystem* System = nullptr;
	mutable TArray<FPlace> Places;
	mutable bool bStale = true;
	mutable TMultiMap<FString, FSoftObjectPath> Paths;
	mutable bool bWriteDefaults = false;
	/** One new object of a class to compare with */
	mutable TMap<UClass*, TStrongObjectPtr<UObject>> NewObjects;
	TMap<FString, FPlace> Names;
	TArray<FPlace> Added;
	TArray<FString> Notes;
	/** Inputs that got a value, a mode of the module can hide them */
	TArray<TPair<FPlace, FString>> Touched;
	/** Lines that name a part below them */
	TArray<TPair<FPlace, FString>> Later;
	/** The script is the text of another asset, see FClaireonTreeText::IsFromOther */
	bool bFromOther = false;
	int32 ValuesSet = 0;
	int32 Removed = 0;
};
