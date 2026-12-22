// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/IClaireonTool.h"

class UAnimBlueprint;
class UAnimStateNodeBase;
class UAnimStateTransitionNode;
class UAnimationStateMachineGraph;
class UEdGraph;
class UEdGraphNode;

/** Anim graphs and state machines of an Anim Blueprint as text */
class FClaireonAnimScript
{
public:
	explicit FClaireonAnimScript(UAnimBlueprint* InBlueprint);

	/** Runs a script with the arguments of animbp_apply_delta, an error or a dry run changes nothing */
	static IClaireonTool::FToolResult Apply(const TSharedPtr<FJsonObject>& Arguments, const FString& Script);
	static UAnimBlueprint* Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError);

	/** All anim graphs and state machines, or only the one with this name */
	FString Write(const FString& Only) const;
	bool Run(const FString& Script, FString& OutError);
	FString Report() const;

private:
	struct FLine
	{
		int32 Number = 0;
		int32 Indent = 0;
		FString Text;
	};
	/** A line with the lines indented under it */
	struct FBlock
	{
		FLine Head;
		TArray<FLine> Body;
	};

	static TArray<FBlock> Split(const TArray<FLine>& Lines);
	static FString Quote(const FString& Name);
	static FString Unquote(const FString& Name);
	static FString Quoted(int32 Number, const FString& Text, const FString& Error);

	/** The node that takes the result of a graph */
	static UEdGraphNode* ResultNode(const UEdGraph* Graph);
	static bool IsInMachine(const UEdGraph* Graph);
	/** Name of a graph, its path in the Blueprint when other graphs are called the same */
	FString NameOf(const UEdGraph* Graph) const;
	UEdGraph* FindGraph(const FString& Name) const;
	static FString WriteBody(const UEdGraph* Graph, const FString& Indent, const TCHAR* ResultName);
	static FString WriteMachine(const UAnimationStateMachineGraph* Machine);
	static FString WriteSettings(const UEdGraphNode* Node, const FString& Indent);

	bool RunBody(UEdGraph* Graph, const TArray<FLine>& Body, FString& OutError);
	bool RunMembers(const TArray<FLine>& Lines, FString& OutError);
	bool RunMachine(UAnimationStateMachineGraph* Machine, const TArray<FLine>& Body, FString& OutError);
	bool MakeState(UAnimationStateMachineGraph* Machine, const FString& Kind, const FString& Rest, FString& OutError);
	bool RunState(UAnimStateNodeBase* State, const FBlock& Block, FString& OutError);
	/** 'SharedRules = Name' and 'SharedCrossfade = Name', transitions with the same name use one rule or blend */
	bool RunShared(UAnimStateTransitionNode* Link, const FString& Text, FString& OutError);
	bool RunAlias(UAnimationStateMachineGraph* Machine, UAnimStateNodeBase* State, const FString& Value, FString& OutError);
	bool RunDelete(UAnimationStateMachineGraph* Machine, const FString& Text, FString& OutError);
	/** 'A -> B' or 'A -> B #id', Out stays null when there is no such transition yet */
	bool FindTransition(UAnimationStateMachineGraph* Machine, const FString& Text, UAnimStateNodeBase*& OutFrom, UAnimStateNodeBase*& OutTo, UAnimStateTransitionNode*& Out, FString& OutError) const;
	/** Sets 'Name = value' of the node, false in bOutSetting when it is a line of the graph instead */
	static bool RunSetting(UEdGraphNode* Node, const FString& Text, bool& bOutSetting, FString& OutError);
	static UAnimStateNodeBase* FindState(const UAnimationStateMachineGraph* Machine, const FString& Name);
	static UEdGraphNode* EntryTarget(const UAnimationStateMachineGraph* Machine);
	void PlaceNew(UAnimationStateMachineGraph* Machine) const;

	UAnimBlueprint* Blueprint;
	TSet<UEdGraphNode*> NewStates;
	int32 NewTransitions = 0;
	int32 Removed = 0;
	int32 Graphs = 0;
};
