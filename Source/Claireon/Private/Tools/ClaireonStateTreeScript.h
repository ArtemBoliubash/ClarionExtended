// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class UScriptStruct;
class UStateTree;
class UStateTreeEditorData;
class UStateTreeState;
struct FInstancedPropertyBag;
struct FPropertyBagPropertyDesc;
struct FPropertyBindingPath;
struct FStateTreeEditorNode;
struct FStateTreeStateLink;
struct FStateTreeTransition;

/** State Tree as indented text, read and edited in the same form */
class FClaireonStateTreeScript
{
public:
	explicit FClaireonStateTreeScript(UStateTree* InTree);

	/** Copy with the same ids that a script can be checked on */
	static UStateTree* MakeCopy(const UStateTree* Original);

	/** The tree, changed values only */
	FString Write() const;
	/** Runs the script, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** Repairs links and tells the open editor about the changes */
	void Finish();
	/** What the script did and the ids of new parts */
	FString Report() const;

private:
	/** A state, a transition or a node, pointers are valid until the next change */
	struct FPlace
	{
		FGuid Id;
		UStateTreeState* State = nullptr;
		FStateTreeTransition* Transition = nullptr;
		FStateTreeEditorNode* Node = nullptr;
		TArray<FStateTreeEditorNode>* Row = nullptr;
		int32 Index = INDEX_NONE;
		/** Property path from the state, or from the editor data for a global node */
		FString Path;

		bool IsState() const { return State && !Transition && !Node; }
		bool IsTransition() const { return Transition && !Node; }
	};
	/** A line that needs the whole tree */
	struct FLater
	{
		FGuid Id;
		FString Line;
	};

	void Walk(TFunctionRef<void(const FPlace&)> Visit) const;
	bool Find(const FGuid& Id, FPlace& Out) const;
	bool FindId(const FString& Text, FGuid& OutId, FString& OutError) const;
	FString ShortId(const FGuid& Id) const;
	UObject* OwnerOf(const FPlace& Place) const;
	FInstancedPropertyBag* RootParameters() const;

	void WriteState(UStateTreeState* State, const FString& Indent, FString& Out) const;
	void WriteNode(const FPlace& Place, const FString& Indent, FString& Out) const;
	void WriteBindings(const FPlace& Place, const FString& Indent, FString& Out) const;
	void WriteParameters(const FInstancedPropertyBag& Bag, const UObject* Owner, const FString& Indent, FString& Out) const;
	FString LinkText(const FStateTreeStateLink& Link) const;
	/** '#id', '#id.Node', '#id.Parameters', '#id.Event', 'Parameters' or the name of context data */
	FString StructText(const FGuid& StructId) const;
	/** 'State', 'Transition' or the class of the node */
	static FString KindText(const FPlace& Place);
	static FString TypeText(const FPropertyBagPropertyDesc& Desc);

	bool RunNodeLine(const FClaireonTreeText::FNodeLine& Line, const FGuid* Above, FGuid& OutId, FString& OutError);
	bool RunValue(const FGuid& Id, const FString& Line, FString& OutError);
	bool RunParameter(UObject* Owner, FInstancedPropertyBag& Bag, const FString& BagPath, const FString& Line, FString& OutError);
	bool RunStateLink(const FLater& Link, FString& OutError);
	bool RunBinding(const FLater& Link, FString& OutError);
	bool Remove(const FString& Text, FString& OutError);
	bool MakeNode(const FString& Class, UObject* Outer, FStateTreeEditorNode& OutNode, FString& OutError) const;
	/** Puts a node into the list of its kind, global when Above is null */
	bool Insert(FStateTreeEditorNode& Node, const FGuid* Above, int32 Index, FString& OutError);
	bool Move(const FPlace& Place, const FGuid* Above, int32 Index, FString& OutError);
	bool MoveState(UStateTreeState* State, UStateTreeState* NewParent, int32 Index, FString& OutError);
	bool ParseStruct(const FString& Text, FGuid& OutStructId, FString& OutPath, FString& OutError) const;
	static bool ParseType(const FString& Text, FName Name, FPropertyBagPropertyDesc& Out, FString& OutError);
	/** Lets the state react as after an edit in the details panel */
	static void Changed(UStateTreeState* State, const FString& Property);
	/** Name in front of the first '.', '[' or operator */
	static FString Head(const FString& Line);

	UStateTree* Tree = nullptr;
	UStateTreeEditorData* Data = nullptr;
	TMap<FString, FGuid> Names;
	TArray<FGuid> NewIds;
	TArray<FLater> StateLinks;
	TArray<FLater> LinkedValues;
	TArray<FLater> Bindings;
	int32 ValuesSet = 0;
	int32 Removed = 0;
};
