// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonAnimScript.h"
#include "Tools/ClaireonAnimNodeText.h"
#include "Tools/ClaireonGraphExpression.h"
#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/ClaireonTool_GetBlueprintGraph.h"
#include "Tools/ClaireonAssetUtils.h"
#include "ClaireonBlueprintHelpers.h"
#include "ClaireonPathResolver.h"
#include "AnimGraphNode_CustomTransitionResult.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_StateResult.h"
#include "AnimGraphNode_TransitionPoseEvaluator.h"
#include "AnimGraphNode_TransitionResult.h"
#include "AnimStateAliasNode.h"
#include "AnimStateConduitNode.h"
#include "AnimStateEntryNode.h"
#include "AnimStateNode.h"
#include "AnimStateTransitionNode.h"
#include "Animation/AnimBlueprint.h"
#include "AnimationGraphSchema.h"
#include "AnimationStateMachineGraph.h"
#include "AnimationStateMachineSchema.h"
#include "AnimationTransitionSchema.h"
#include "BlueprintEditor.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ScopedTransaction.h"
#include "Subsystems/AssetEditorSubsystem.h"

FClaireonAnimScript::FClaireonAnimScript(UAnimBlueprint* InBlueprint)
	: Blueprint(InBlueprint)
{
}

UAnimBlueprint* FClaireonAnimScript::Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError)
{
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	const auto Resolved = ClaireonPathResolver::Resolve(Path);
	OutError = Resolved.bSuccess ? FString::Printf(TEXT("failed to load Anim Blueprint '%s'"), *Path) : Resolved.Error;
	return Resolved.bSuccess ? LoadObject<UAnimBlueprint>(nullptr, *Resolved.ResolvedPath.Path) : nullptr;
}

IClaireonTool::FToolResult FClaireonAnimScript::Apply(const TSharedPtr<FJsonObject>& Arguments, const FString& Script)
{
	FString Error;
	UAnimBlueprint* Blueprint = Load(Arguments, Error);
	if (!Blueprint)
	{
		return IClaireonTool::MakeErrorResult(Error);
	}
	bool bDryRun = false;
	Arguments->TryGetBoolField(TEXT("dry_run"), bDryRun);
	if (GEditor->IsTransactionActive())
	{
		return IClaireonTool::MakeErrorResult(TEXT("another transaction is open"));
	}
	// The edits below open the asset editor, inside the transaction an undo would take its objects apart
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Blueprint);
	UPackage* Package = Blueprint->GetPackage();
	const bool bWasDirty = Package->IsDirty();
	FClaireonAnimScript Runner(Blueprint);
	FGuid TransactionId;
	bool bOk = false;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyAnimScript", "[Claireon] Apply Script"));
		Blueprint->Modify();
		TransactionId = GUndo ? GUndo->GetContext().TransactionId : FGuid();
		bOk = Runner.Run(Script, Error);
	}
	if (!bOk || bDryRun)
	{
		if (GEditor->Trans && GEditor->Trans->GetUndoContext(false).TransactionId == TransactionId)
		{
			GEditor->UndoTransaction(/*bCanRedo=*/false);
		}
		if (!bWasDirty)
		{
			Package->SetDirtyFlag(false);
		}
		return bOk ? IClaireonTool::MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok: ") + Runner.Report())
			: IClaireonTool::MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error + TEXT(" (nothing was changed)")));
	}
	FString Status = Runner.Report();
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), ClaireonAssetUtils::CompileAndSave(Blueprint, Arguments, Status));
	return IClaireonTool::MakeSuccessResult(Data, Status);
}

TArray<FClaireonAnimScript::FBlock> FClaireonAnimScript::Split(const TArray<FLine>& Lines)
{
	TArray<FBlock> Out;
	int32 Base = MAX_int32;
	for (const FLine& Line : Lines)
	{
		Base = FMath::Min(Base, Line.Indent);
	}
	for (const FLine& Line : Lines)
	{
		if (Line.Indent <= Base || Out.IsEmpty())
		{
			Out.Add({ Line, {} });
			continue;
		}
		Out.Last().Body.Add(Line);
	}
	return Out;
}

FString FClaireonAnimScript::Quote(const FString& Name)
{
	return Name.Contains(TEXT(" ")) || Name.Contains(TEXT(",")) ? TEXT("\"") + Name + TEXT("\"") : Name;
}

FString FClaireonAnimScript::Unquote(const FString& Name)
{
	FString Out = Name.TrimStartAndEnd();
	if (Out.Len() > 1 && Out.StartsWith(TEXT("\"")) && Out.EndsWith(TEXT("\"")))
	{
		Out = Out.Mid(1, Out.Len() - 2);
	}
	return Out;
}

FString FClaireonAnimScript::Quoted(int32 Number, const FString& Text, const FString& Error)
{
	return FString::Printf(TEXT("script line %d '%s': %s"), Number, *Text, *Error);
}

UEdGraphNode* FClaireonAnimScript::ResultNode(const UEdGraph* Graph)
{
	const TObjectPtr<UEdGraphNode>* Found = Graph->Nodes.FindByPredicate([](const UEdGraphNode* Node)
	{
		return Node && (Node->IsA<UAnimGraphNode_Root>() || Node->IsA<UAnimGraphNode_StateResult>() || Node->IsA<UAnimGraphNode_TransitionResult>() || Node->IsA<UAnimGraphNode_CustomTransitionResult>());
	});
	return Found ? Found->Get() : nullptr;
}

bool FClaireonAnimScript::IsInMachine(const UEdGraph* Graph)
{
	const UAnimStateNodeBase* Owner = Cast<UAnimStateNodeBase>(Graph->GetOuter());
	const UAnimStateTransitionNode* Link = Cast<UAnimStateTransitionNode>(Owner);
	// The transition that made a shared rule can be gone or have another one now
	return Owner && (Owner->GetBoundGraph() == Graph || Graph->GetSchema()->IsA<UAnimationTransitionSchema>() || (Link && Link->GetCustomTransitionGraph() == Graph));
}

FString FClaireonAnimScript::NameOf(const UEdGraph* Graph) const
{
	return ClaireonBlueprintHelpers::FindGraphByName(Blueprint, Graph->GetName()) == Graph && !IsInMachine(Graph) ? Graph->GetName() : Graph->GetPathName(Blueprint);
}

UEdGraph* FClaireonAnimScript::FindGraph(const FString& Name) const
{
	return ClaireonBlueprintHelpers::FindGraphByName(Blueprint, Name);
}

FString FClaireonAnimScript::Write(const FString& Only) const
{
	TArray<UEdGraph*> All;
	Blueprint->GetAllGraphs(All);
	FString Out;
	TArray<FString> Others;
	for (const UEdGraph* Graph : All)
	{
		if (!Graph || IsInMachine(Graph) || (!Only.IsEmpty() && Only != Graph->GetName() && Only != NameOf(Graph)))
		{
			continue;
		}
		if (const UAnimationStateMachineGraph* Machine = Cast<UAnimationStateMachineGraph>(Graph))
		{
			Out += TEXT("machine ") + Quote(NameOf(Graph)) + TEXT("\n") + WriteMachine(Machine);
		}
		else if (Graph->GetSchema()->IsA<UAnimationGraphSchema>() || !Only.IsEmpty())
		{
			Out += TEXT("graph ") + Quote(NameOf(Graph)) + TEXT("\n") + WriteBody(Graph, TEXT("    "), TEXT("Output"));
		}
		else if (!Graph->Nodes.IsEmpty())
		{
			Others.Add(NameOf(Graph));
		}
	}
	return Out + (Others.IsEmpty() ? FString() : TEXT("# other graphs, read them with bp_get_graph: ") + FString::Join(Others, TEXT(", ")) + TEXT("\n"));
}

FString FClaireonAnimScript::WriteBody(const UEdGraph* Graph, const FString& Indent, const TCHAR* ResultName)
{
	FString Text;
	TArray<UEdGraphNode*> Hidden;
	UEdGraphNode* Result = ResultNode(Graph);
	if (Result)
	{
		// The result node is always there, 'Output' is its input and 'Output.X' a setting
		const UEdGraphPin* const* Input = Result->Pins.FindByPredicate([](const UEdGraphPin* Pin) { return Pin && !Pin->bHidden && Pin->Direction == EGPD_Input; });
		const FString InputName = Input ? (*Input)->PinName.ToString() : FString();
		TArray<FString> Lines;
		ClaireonTool_GetBlueprintGraph::BuildGraphText(Graph, { Result }, false, true).ParseIntoArrayLines(Lines);
		for (int32 Index = 1; Index < Lines.Num(); ++Index)
		{
			FString Name;
			FString Value;
			const FString Line = Lines[Index].TrimStart();
			const TCHAR* Sign = Line.Contains(TEXT(" <- ")) ? TEXT(" <- ") : TEXT(" = ");
			if (Line.Split(Sign, &Name, &Value))
			{
				Text += ResultName + (Name == InputName ? FString() : TEXT(".") + Name) + Sign + Value + TEXT("\n");
			}
		}
		Hidden.Add(Result);
		for (const UEdGraphPin* Pin : Result->Pins)
		{
			FClaireonGraphExpression::OfPin(Pin, Hidden);
		}
	}
	TArray<UEdGraphNode*> Nodes;
	for (UEdGraphNode* Node : Graph->Nodes)
	{
		if (Node && !Hidden.Contains(Node))
		{
			Nodes.Add(Node);
		}
	}
	Text += ClaireonTool_GetBlueprintGraph::BuildGraphText(Graph, Nodes, false, true);
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	FString Out;
	for (const FString& Line : Lines)
	{
		Out += Indent + Line + TEXT("\n");
	}
	return Out;
}

FString FClaireonAnimScript::WriteSettings(const UEdGraphNode* Node, const FString& Indent)
{
	TArray<FString> Lines;
	FClaireonPropertyText::Write(Node, Indent, { TEXT("NodeComment") }).ParseIntoArrayLines(Lines);
	FString Out;
	for (const FString& Line : Lines)
	{
		// Every state has events, only those with a name say something. Every new transition allows inertialization
		Out += Line.Contains(TEXT(" = (Guid=")) || Line.EndsWith(TEXT("bAllowInertializationForSelfTransitions = True")) ? FString() : Line + TEXT("\n");
	}
	return Out;
}

UEdGraphNode* FClaireonAnimScript::EntryTarget(const UAnimationStateMachineGraph* Machine)
{
	return Machine->EntryNode ? Machine->EntryNode->GetOutputNode() : nullptr;
}

FString FClaireonAnimScript::WriteMachine(const UAnimationStateMachineGraph* Machine)
{
	const FString Indent = TEXT("    ");
	const FString Inner = Indent + Indent;
	FString States;
	FString Links;
	TSet<const UEdGraph*> Rules;
	TMap<TPair<const UEdGraphNode*, const UEdGraphNode*>, int32> Count;
	for (const UEdGraphNode* Node : Machine->Nodes)
	{
		if (const UAnimStateTransitionNode* Link = Cast<UAnimStateTransitionNode>(Node))
		{
			++Count.FindOrAdd({ Link->GetPreviousState(), Link->GetNextState() });
		}
	}
	for (const UEdGraphNode* Node : Machine->Nodes)
	{
		if (const UAnimStateTransitionNode* Link = Cast<UAnimStateTransitionNode>(Node))
		{
			const UAnimStateNodeBase* From = Link->GetPreviousState();
			const UAnimStateNodeBase* To = Link->GetNextState();
			if (!From || !To)
			{
				continue;
			}
			// The id is needed only where two states have several transitions
			const FString Id = Count[{ From, To }] > 1 ? TEXT(" #") + FClaireonGraphExpression::NodeId(Link) : FString();
			Links += Indent + Quote(From->GetStateName()) + TEXT(" -> ") + Quote(To->GetStateName()) + Id + TEXT("\n") + WriteSettings(Link, Inner);
			Links += Link->bSharedCrossfade ? Inner + TEXT("SharedCrossfade = ") + Quote(Link->SharedCrossfadeName) + TEXT("\n") : FString();
			Links += Link->bSharedRules ? Inner + TEXT("SharedRules = ") + Quote(Link->SharedRulesName) + TEXT("\n") : FString();
			// A shared rule stands under the first of its transitions
			bool bSeen = false;
			Rules.Add(Link->BoundGraph, &bSeen);
			Links += Link->BoundGraph && !bSeen ? WriteBody(Link->BoundGraph, Inner, TEXT("Rule")) : FString();
			Links += Link->GetCustomTransitionGraph() ? Inner + TEXT("blend\n") + WriteBody(Link->GetCustomTransitionGraph(), Inner + Indent, TEXT("Output")) : FString();
		}
		else if (const UAnimStateAliasNode* Alias = Cast<UAnimStateAliasNode>(Node))
		{
			TArray<FString> Names;
			for (const TWeakObjectPtr<UAnimStateNodeBase>& State : Alias->GetAliasedStates())
			{
				if (State.IsValid())
				{
					Names.Add(Quote(State->GetStateName()));
				}
			}
			Names.Sort();
			States += Indent + TEXT("alias ") + Quote(Alias->GetStateName()) + TEXT("\n");
			States += Alias->bGlobalAlias || !Names.IsEmpty() ? Inner + TEXT("States = ") + (Alias->bGlobalAlias ? TEXT("all") : FString::Join(Names, TEXT(", "))) + TEXT("\n") : FString();
		}
		else if (const UAnimStateNodeBase* State = Cast<UAnimStateNodeBase>(Node))
		{
			const bool bConduit = State->IsA<UAnimStateConduitNode>();
			States += Indent + (bConduit ? TEXT("conduit ") : TEXT("state ")) + Quote(State->GetStateName()) + TEXT("\n") + WriteSettings(State, Inner);
			States += State->GetBoundGraph() ? WriteBody(State->GetBoundGraph(), Inner, bConduit ? TEXT("Rule") : TEXT("Output")) : FString();
		}
	}
	const UAnimStateNodeBase* Entry = Cast<UAnimStateNodeBase>(EntryTarget(Machine));
	return (Entry ? Indent + TEXT("Entry -> ") + Quote(Entry->GetStateName()) + TEXT("\n") : FString()) + States + Links;
}

bool FClaireonAnimScript::Run(const FString& Script, FString& OutError)
{
	TArray<FString> Texts;
	Script.ParseIntoArrayLines(Texts, false);
	TArray<FLine> Lines;
	for (int32 Index = 0; Index < Texts.Num(); ++Index)
	{
		const FString Text = FClaireonPropertyText::CleanLine(Texts[Index]);
		if (Text.TrimStart().IsEmpty())
		{
			continue;
		}
		int32 Indent = 0;
		for (int32 Space = 0; Space < Text.Len() && FChar::IsWhitespace(Text[Space]); ++Space)
		{
			Indent += Text[Space] == TEXT('\t') ? 4 : 1;
		}
		Lines.Add({ Index + 1, Indent, Text.TrimStart() });
	}
	TArray<FLine> Members;
	const TArray<FBlock> Blocks = Split(Lines);
	for (const FBlock& Block : Blocks)
	{
		const FString& Text = Block.Head.Text;
		if (Text.StartsWith(TEXT("var ")) || Text.StartsWith(TEXT("delvar ")) || Text.StartsWith(TEXT("default ")))
		{
			Members.Add(Block.Head);
		}
	}
	if (!Members.IsEmpty() && !RunMembers(Members, OutError))
	{
		return false;
	}
	for (const FBlock& Block : Blocks)
	{
		FString Kind;
		FString Name;
		if (Members.ContainsByPredicate([&Block](const FLine& Line) { return Line.Number == Block.Head.Number; }))
		{
			continue;
		}
		if (!Block.Head.Text.Split(TEXT(" "), &Kind, &Name) || (Kind != TEXT("graph") && Kind != TEXT("machine")))
		{
			OutError = Quoted(Block.Head.Number, Block.Head.Text, TEXT("expected 'graph Name' or 'machine Name' with its lines indented below"));
			return false;
		}
		Name = Unquote(Name);
		UEdGraph* Graph = FindGraph(Name);
		UAnimationStateMachineGraph* Machine = Cast<UAnimationStateMachineGraph>(Graph);
		if (!Graph || (Kind == TEXT("machine")) != (Machine != nullptr))
		{
			OutError = Quoted(Block.Head.Number, Block.Head.Text, Kind == TEXT("graph") ? FString::Printf(TEXT("no graph '%s'"), *Name)
				: FString::Printf(TEXT("no state machine '%s', make its node in a graph first: 'm = AnimGraphNode_StateMachine' and 'm.Name = %s'"), *Name, *Name));
			return false;
		}
		if (Machine ? !RunMachine(Machine, Block.Body, OutError) : !RunBody(Graph, Block.Body, OutError))
		{
			return false;
		}
	}
	return true;
}

bool FClaireonAnimScript::RunMembers(const TArray<FLine>& Lines, FString& OutError)
{
	TArray<UEdGraph*> All;
	Blueprint->GetAllGraphs(All);
	UEdGraph* const* Graph = All.FindByPredicate([](const UEdGraph* Candidate) { return Candidate && Candidate->GetSchema()->IsA<UEdGraphSchema_K2>(); });
	if (!Graph)
	{
		OutError = TEXT("the Blueprint has no graph");
		return false;
	}
	return RunBody(*Graph, Lines, OutError);
}

bool FClaireonAnimScript::RunBody(UEdGraph* Graph, const TArray<FLine>& Body, FString& OutError)
{
	if (Body.IsEmpty())
	{
		return true;
	}
	int32 Base = MAX_int32;
	for (const FLine& Line : Body)
	{
		Base = FMath::Min(Base, Line.Indent);
	}
	const UEdGraphNode* Result = ResultNode(Graph);
	FString Script;
	int32 Number = 1;
	for (const FLine& Line : Body)
	{
		// Empty lines before it keep the line numbers of errors right
		for (; Number < Line.Number; ++Number)
		{
			Script += TEXT("\n");
		}
		FString Text = Line.Text;
		for (const TCHAR* Word : { TEXT("Output "), TEXT("Rule "), TEXT("Output."), TEXT("Rule.") })
		{
			FString Rest = Text;
			if (Result && Line.Indent == Base && Rest.StartsWith(Word, ESearchCase::CaseSensitive) && FString(Word).EndsWith(TEXT(".")))
			{
				Text = FClaireonGraphExpression::NodeId(Result) + Rest.RightChop(FCString::Strlen(Word) - 1);
				break;
			}
			const bool bResult = Result && Line.Indent == Base && Rest.RemoveFromStart(Word, ESearchCase::CaseSensitive);
			if (bResult && (Rest.StartsWith(TEXT("<-")) || Rest.StartsWith(TEXT("="))))
			{
				const UEdGraphPin* const* Pin = Result->Pins.FindByPredicate([](const UEdGraphPin* Candidate) { return Candidate && !Candidate->bHidden && Candidate->Direction == EGPD_Input; });
				// '= Speed > 1' is meant as an expression, only a plain value is a default
				const FString Value = Rest.RightChop(Rest.StartsWith(TEXT("=")) ? 1 : 2).TrimStartAndEnd();
				const bool bLiteral = Value == TEXT("true") || Value == TEXT("false");
				const FString Target = FClaireonGraphExpression::NodeId(Result) + TEXT(".") + (Pin ? (*Pin)->PinName.ToString() : TEXT("Result"));
				// A node of this body may have its line further down
				FString Id;
				FString Unused;
				const bool bNode = Value.Split(TEXT("."), &Id, &Unused) && Body.ContainsByPredicate([&Id, Base](const FLine& Other) { return Other.Indent == Base && Other.Text.StartsWith(Id + TEXT(" "), ESearchCase::CaseSensitive); });
				const bool bPlain = bNode && !Unused.Contains(TEXT(".")) && !Unused.Contains(TEXT(" ")) && !Unused.Contains(TEXT("("));
				Text = bPlain ? Value + TEXT(" -> ") + Target : Target + (bLiteral ? TEXT(" = ") : TEXT(" <- ")) + Value;
				break;
			}
		}
		Script += FString::ChrN(Line.Indent - Base, TEXT(' ')) + Text + TEXT("\n");
		++Number;
	}
	const TSharedRef<FJsonObject> Arguments = MakeShared<FJsonObject>();
	Arguments->SetStringField(TEXT("asset_path"), Blueprint->GetPathName());
	Arguments->SetStringField(TEXT("graph_name"), Graph->GetPathName(Blueprint));
	Arguments->SetStringField(TEXT("script"), Script);
	ClaireonTool_ApplyBlueprintDelta Tool;
	Tool.bCallerUndoes = true;
	const TSharedPtr<FBlueprintEditor> Editor = StaticCastSharedPtr<FBlueprintEditor>(FKismetEditorUtilities::GetIBlueprintEditorForObject(Blueprint, false));
	TArray<TSharedPtr<SDockTab>> Tabs;
	const bool bWasOpen = !Editor.IsValid() || Editor->FindOpenTabsContainingDocument(Graph, Tabs);
	const IClaireonTool::FToolResult Applied = Tool.Execute(Arguments);
	// The layout opens the graph to measure its nodes, a state machine would leave a tab for each state and rule
	if (!bWasOpen && IsInMachine(Graph))
	{
		Editor->CloseDocumentTab(Graph);
	}
	OutError = Applied.ErrorMessage;
	++Graphs;
	return !Applied.bIsError;
}

UAnimStateNodeBase* FClaireonAnimScript::FindState(const UAnimationStateMachineGraph* Machine, const FString& Name)
{
	for (UEdGraphNode* Node : Machine->Nodes)
	{
		UAnimStateNodeBase* State = Cast<UAnimStateNodeBase>(Node);
		if (State && !State->IsA<UAnimStateTransitionNode>() && State->GetStateName() == Name)
		{
			return State;
		}
	}
	return nullptr;
}

bool FClaireonAnimScript::RunMachine(UAnimationStateMachineGraph* Machine, const TArray<FLine>& Body, FString& OutError)
{
	Machine->Modify();
	const TArray<FBlock> Blocks = Split(Body);
	const auto IsState = [](const FString& Text, FString& OutKind, FString& OutRest)
	{
		return Text.Split(TEXT(" "), &OutKind, &OutRest) && (OutKind == TEXT("state") || OutKind == TEXT("conduit") || OutKind == TEXT("alias")) && !OutRest.TrimStart().StartsWith(TEXT("->"));
	};
	FString Kind;
	FString Rest;
	// All states come first, transitions and aliases name also those further down
	for (const FBlock& Block : Blocks)
	{
		if (IsState(Block.Head.Text, Kind, Rest) && !MakeState(Machine, Kind, Rest, OutError))
		{
			OutError = Quoted(Block.Head.Number, Block.Head.Text, OutError);
			return false;
		}
	}
	for (const FBlock& Block : Blocks)
	{
		const FString& Text = Block.Head.Text;
		FString Target;
		bool bOk = true;
		if (IsState(Text, Kind, Rest))
		{
			FString Old;
			FString New = Rest;
			Rest.Split(TEXT(" as "), &Old, &New);
			if (!RunState(FindState(Machine, Unquote(New)), Block, OutError))
			{
				return false;
			}
			continue;
		}
		if (Text.StartsWith(TEXT("del ")))
		{
			bOk = RunDelete(Machine, Text.Mid(4), OutError);
		}
		else if (Text.Split(TEXT("->"), &Rest, &Target) && Rest.TrimEnd() == TEXT("Entry") && !FindState(Machine, TEXT("Entry")))
		{
			UAnimStateNodeBase* State = FindState(Machine, Unquote(Target));
			UEdGraphPin* Pin = Machine->EntryNode && !Machine->EntryNode->Pins.IsEmpty() ? Machine->EntryNode->Pins[0] : nullptr;
			bOk = State && Pin;
			OutError = FString::Printf(TEXT("no state '%s'"), *Unquote(Target));
			if (bOk)
			{
				Machine->EntryNode->Modify();
				State->Modify();
				Pin->BreakAllPinLinks();
				Pin->MakeLinkTo(State->GetInputPin());
			}
		}
		else if (!Target.IsEmpty())
		{
			UAnimStateNodeBase* From = nullptr;
			UAnimStateNodeBase* To = nullptr;
			UAnimStateTransitionNode* Link = nullptr;
			bOk = FindTransition(Machine, Text, From, To, Link, OutError);
			if (bOk && !Link)
			{
				Link = FEdGraphSchemaAction_NewStateNode::SpawnNodeFromTemplate<UAnimStateTransitionNode>(Machine, NewObject<UAnimStateTransitionNode>(), FVector2f(0.f, 0.f), false);
				Link->CreateConnections(From, To);
				++NewTransitions;
			}
			if (bOk && !RunState(Link, Block, OutError))
			{
				return false;
			}
		}
		else
		{
			bOk = false;
			OutError = TEXT("expected 'state Name', 'conduit Name', 'alias Name', 'Entry -> Name', 'A -> B' or 'del Name'");
		}
		if (!bOk)
		{
			OutError = Quoted(Block.Head.Number, Text, OutError);
			return false;
		}
	}
	PlaceNew(Machine);
	Machine->NotifyGraphChanged();
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	return true;
}

bool FClaireonAnimScript::MakeState(UAnimationStateMachineGraph* Machine, const FString& Kind, const FString& Rest, FString& OutError)
{
	FString Old;
	FString Name = Rest;
	const bool bRename = Rest.Split(TEXT(" as "), &Old, &Name);
	Name = Unquote(Name);
	UAnimStateNodeBase* State = FindState(Machine, bRename ? Unquote(Old) : Name);
	if (bRename && (!State || FindState(Machine, Name)))
	{
		OutError = State ? FString::Printf(TEXT("there is a state '%s' already"), *Name) : FString::Printf(TEXT("no state '%s'"), *Unquote(Old));
		return false;
	}
	if (Name.IsEmpty() || Name.Contains(TEXT(".")) || Name.Contains(TEXT("/")))
	{
		OutError = FString::Printf(TEXT("'%s' is not a name of a state"), *Name);
		return false;
	}
	const UClass* Class = Kind == TEXT("alias") ? UAnimStateAliasNode::StaticClass() : Kind == TEXT("conduit") ? UAnimStateConduitNode::StaticClass() : UAnimStateNode::StaticClass();
	if (State && !State->IsA(Class))
	{
		OutError = FString::Printf(TEXT("'%s' is not a %s"), *State->GetStateName(), *Kind);
		return false;
	}
	if (!State)
	{
		State = FEdGraphSchemaAction_NewStateNode::SpawnNodeFromTemplate<UAnimStateNodeBase>(Machine, NewObject<UAnimStateNodeBase>(GetTransientPackage(), Class), FVector2f(0.f, 0.f), false);
		NewStates.Add(State);
	}
	if (State->GetStateName() != Name)
	{
		State->Modify();
		State->OnRenameNode(Name);
	}
	return true;
}

bool FClaireonAnimScript::RunSetting(UEdGraphNode* Node, const FString& Text, bool& bOutSetting, FString& OutError)
{
	int32 End = 0;
	while (End < Text.Len() && (FChar::IsAlnum(Text[End]) || Text[End] == TEXT('_')))
	{
		++End;
	}
	bOutSetting = FClaireonPropertyText::IsAssignment(Text) && FindFProperty<FProperty>(Node->GetClass(), FName(*Text.Left(End)));
	return !bOutSetting || FClaireonPropertyText::Apply(Node, Text, OutError);
}

bool FClaireonAnimScript::RunState(UAnimStateNodeBase* State, const FBlock& Block, FString& OutError)
{
	State->Modify();
	UAnimStateTransitionNode* Link = Cast<UAnimStateTransitionNode>(State);
	TArray<FLine> Body;
	TArray<FLine> Blend;
	for (const FBlock& Part : Split(Block.Body))
	{
		FString States = Part.Head.Text;
		if (State->IsA<UAnimStateAliasNode>() && States.RemoveFromStart(TEXT("States =")))
		{
			if (!RunAlias(CastChecked<UAnimationStateMachineGraph>(State->GetGraph()), State, States, OutError))
			{
				OutError = Quoted(Part.Head.Number, Part.Head.Text, OutError);
				return false;
			}
			continue;
		}
		if (Link && Part.Head.Text == TEXT("blend"))
		{
			Blend = Part.Body;
			continue;
		}
		if (Link && Part.Head.Text.StartsWith(TEXT("Shared")) && FClaireonPropertyText::IsAssignment(Part.Head.Text))
		{
			if (!RunShared(Link, Part.Head.Text, OutError))
			{
				OutError = Quoted(Part.Head.Number, Part.Head.Text, OutError);
				return false;
			}
			continue;
		}
		// The engine drops the blend graph when this is set again
		if (Link && Link->GetCustomTransitionGraph() && Part.Head.Text.Replace(TEXT(" "), TEXT("")) == TEXT("LogicType=TLT_Custom"))
		{
			continue;
		}
		bool bSetting = false;
		if (!RunSetting(State, Part.Head.Text, bSetting, OutError))
		{
			OutError = Quoted(Part.Head.Number, Part.Head.Text, OutError);
			return false;
		}
		if (!bSetting)
		{
			Body.Add(Part.Head);
			Body.Append(Part.Body);
		}
	}
	if (!Body.IsEmpty() && !State->GetBoundGraph())
	{
		OutError = Quoted(Body[0].Number, Body[0].Text, TEXT("an alias has no graph, only 'States = A, B' or 'States = all'"));
		return false;
	}
	if (!Body.IsEmpty() && !RunBody(State->GetBoundGraph(), Body, OutError))
	{
		return false;
	}
	if (!Blend.IsEmpty() && !Link->GetCustomTransitionGraph())
	{
		OutError = Quoted(Blend[0].Number, Blend[0].Text, TEXT("the transition has no blend graph, 'LogicType = TLT_Custom' makes it"));
		return false;
	}
	// The blend graph has its two poses from the start and takes no others, so their lines mean those
	const FString Evaluator = UAnimGraphNode_TransitionPoseEvaluator::StaticClass()->GetName();
	for (const FBlock& Part : Split(Blend))
	{
		if (!Part.Head.Text.Contains(Evaluator))
		{
			continue;
		}
		const bool bTarget = Part.Body.ContainsByPredicate([](const FLine& Line) { return Line.Text.StartsWith(TEXT("DataSource")) && Line.Text.Contains(TEXT("Destination")); });
		const TObjectPtr<UEdGraphNode>* Pose = Link->GetCustomTransitionGraph()->Nodes.FindByPredicate([bTarget](const UEdGraphNode* Node)
		{
			const UAnimGraphNode_TransitionPoseEvaluator* Each = Cast<UAnimGraphNode_TransitionPoseEvaluator>(Node);
			return Each && (Each->Node.DataSource == EEvaluatorDataSource::EDS_DestinationPose) == bTarget;
		});
		FString Name;
		if (!Pose || !Part.Head.Text.Split(TEXT(" "), &Name, nullptr))
		{
			continue;
		}
		const FString Id = FClaireonGraphExpression::NodeId(*Pose);
		for (FLine& Line : Blend)
		{
			if (Line.Number == Part.Head.Number)
			{
				Line.Text = FString::Printf(TEXT("%s Pose {%s}"), *Id, *Evaluator);
			}
			for (int32 At = Line.Text.Find(Name + TEXT("."), ESearchCase::CaseSensitive); At != INDEX_NONE; At = Line.Text.Find(Name + TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1))
			{
				if (At == 0 || !(FChar::IsAlnum(Line.Text[At - 1]) || Line.Text[At - 1] == TEXT('_')))
				{
					Line.Text = Line.Text.Left(At) + Id + Line.Text.Mid(At + Name.Len());
				}
			}
		}
	}
	return Blend.IsEmpty() || RunBody(Link->GetCustomTransitionGraph(), Blend, OutError);
}

bool FClaireonAnimScript::RunShared(UAnimStateTransitionNode* Link, const FString& Text, FString& OutError)
{
	FString Kind;
	FString Name;
	Text.Split(TEXT("="), &Kind, &Name);
	Kind.TrimEndInline();
	Name = Unquote(Name);
	const bool bRules = Kind == TEXT("SharedRules");
	if (Name.IsEmpty() || (!bRules && Kind != TEXT("SharedCrossfade")))
	{
		OutError = TEXT("expected 'SharedRules = Name', 'SharedCrossfade = Name' or '= None'");
		return false;
	}
	if (Name == TEXT("None"))
	{
		bRules ? Link->UnshareRules() : Link->UnshareCrossade();
		return true;
	}
	if ((bRules ? Link->SharedRulesName : Link->SharedCrossfadeName) == Name)
	{
		return true;
	}
	const TObjectPtr<UEdGraphNode>* Found = Link->GetGraph()->Nodes.FindByPredicate([&](const UEdGraphNode* Node)
	{
		const UAnimStateTransitionNode* Other = Cast<UAnimStateTransitionNode>(Node);
		return Other && Other != Link && (bRules ? Other->bSharedRules && Other->SharedRulesName == Name : Other->bSharedCrossfade && Other->SharedCrossfadeName == Name);
	});
	const UAnimStateTransitionNode* Other = Found ? CastChecked<UAnimStateTransitionNode>(Found->Get()) : nullptr;
	if (!bRules)
	{
		Other ? Link->UseSharedCrossfade(Other) : Link->MakeCrossfadeShareable(Name);
		return true;
	}
	if (!Other)
	{
		Link->MakeRulesShareable(Name);
		return true;
	}
	// UseSharedRules of the engine compiles the Blueprint in the middle of the script
	UEdGraph* Old = Link->IsBoundGraphShared() ? nullptr : Link->BoundGraph.Get();
	Link->BoundGraph = Other->BoundGraph;
	Link->bSharedRules = true;
	Link->SharedRulesName = Other->SharedRulesName;
	Link->SharedRulesGuid = Other->SharedRulesGuid;
	Link->SharedColor = Other->SharedColor;
	if (Old)
	{
		FBlueprintEditorUtils::RemoveGraph(Blueprint, Old, EGraphRemoveFlags::MarkTransient);
	}
	return true;
}

bool FClaireonAnimScript::RunAlias(UAnimationStateMachineGraph* Machine, UAnimStateNodeBase* State, const FString& Value, FString& OutError)
{
	UAnimStateAliasNode* Alias = CastChecked<UAnimStateAliasNode>(State);
	Alias->bGlobalAlias = Value.TrimStartAndEnd() == TEXT("all");
	Alias->GetAliasedStates().Reset();
	TArray<FString> Names;
	Value.ParseIntoArray(Names, TEXT(","));
	for (const FString& Name : Names)
	{
		UAnimStateNodeBase* Target = Alias->bGlobalAlias ? nullptr : FindState(Machine, Unquote(Name));
		if (!Target && !Alias->bGlobalAlias)
		{
			OutError = FString::Printf(TEXT("no state '%s'"), *Unquote(Name));
			return false;
		}
		if (Target)
		{
			Alias->GetAliasedStates().Add(Target);
		}
	}
	return true;
}

bool FClaireonAnimScript::FindTransition(UAnimationStateMachineGraph* Machine, const FString& Text, UAnimStateNodeBase*& OutFrom, UAnimStateNodeBase*& OutTo, UAnimStateTransitionNode*& Out, FString& OutError) const
{
	FString From;
	FString To;
	FString Id;
	Text.Split(TEXT("->"), &From, &To);
	To.Split(TEXT(" #"), &To, &Id);
	OutFrom = FindState(Machine, Unquote(From));
	OutTo = FindState(Machine, Unquote(To));
	if (!OutFrom || !OutTo)
	{
		OutError = FString::Printf(TEXT("no state '%s'"), *Unquote(OutFrom ? To : From));
		return false;
	}
	if (!OutFrom->GetOutputPin() || !OutTo->GetInputPin())
	{
		OutError = TEXT("these states cannot have a transition");
		return false;
	}
	int32 Found = 0;
	for (UEdGraphNode* Node : Machine->Nodes)
	{
		UAnimStateTransitionNode* Link = Cast<UAnimStateTransitionNode>(Node);
		if (Link && Link->GetPreviousState() == OutFrom && Link->GetNextState() == OutTo && (Id.IsEmpty() || Link->NodeGuid.ToString(EGuidFormats::Digits).StartsWith(Id.TrimStartAndEnd())))
		{
			Out = Link;
			++Found;
		}
	}
	if (Found > 1)
	{
		OutError = TEXT("these states have several transitions, add the id that animbp_get_text shows: 'A -> B #id'");
		return false;
	}
	return true;
}

bool FClaireonAnimScript::RunDelete(UAnimationStateMachineGraph* Machine, const FString& Text, FString& OutError)
{
	TArray<UEdGraphNode*> Old;
	if (Text.Contains(TEXT("->")))
	{
		UAnimStateNodeBase* From = nullptr;
		UAnimStateNodeBase* To = nullptr;
		UAnimStateTransitionNode* Link = nullptr;
		if (!FindTransition(Machine, Text, From, To, Link, OutError))
		{
			return false;
		}
		Old.Add(Link);
	}
	else
	{
		UAnimStateNodeBase* State = FindState(Machine, Unquote(Text));
		for (UEdGraphNode* Node : Machine->Nodes)
		{
			UAnimStateTransitionNode* Link = Cast<UAnimStateTransitionNode>(Node);
			if (State && Link && (Link->GetPreviousState() == State || Link->GetNextState() == State))
			{
				Old.Add(Link);
			}
		}
		Old.Add(State);
	}
	if (!Old.Last())
	{
		OutError = FString::Printf(TEXT("there is no '%s'"), *Text.TrimStartAndEnd());
		return false;
	}
	for (UEdGraphNode* Node : Old)
	{
		NewStates.Remove(Node);
		FBlueprintEditorUtils::RemoveNode(Blueprint, Node, true);
		++Removed;
	}
	return true;
}

void FClaireonAnimScript::PlaceNew(UAnimationStateMachineGraph* Machine) const
{
	// New states stand in columns by their distance from the entry, right of the old ones
	int32 Left = Machine->EntryNode ? Machine->EntryNode->NodePosX + 250 : 0;
	const int32 Top = Machine->EntryNode ? Machine->EntryNode->NodePosY : 0;
	TMap<const UEdGraphNode*, int32> Depth;
	TArray<const UEdGraphNode*> Order;
	const auto Reach = [&Depth, &Order](const UEdGraphNode* Node, int32 At)
	{
		if (Node && !Depth.Contains(Node))
		{
			Depth.Add(Node, At);
			Order.Add(Node);
		}
	};
	Reach(EntryTarget(Machine), 0);
	for (int32 Index = 0; Index < Order.Num(); ++Index)
	{
		for (const UEdGraphNode* Node : Machine->Nodes)
		{
			const UAnimStateTransitionNode* Link = Cast<UAnimStateTransitionNode>(Node);
			if (Link && Link->GetPreviousState() == Order[Index])
			{
				Reach(Link->GetNextState(), Depth[Order[Index]] + 1);
			}
		}
	}
	int32 First = MAX_int32;
	for (const UEdGraphNode* Node : Machine->Nodes)
	{
		if (Node->IsA<UAnimStateNodeBase>() && !Node->IsA<UAnimStateTransitionNode>())
		{
			Reach(Node, 0);
			Left = NewStates.Contains(Node) ? Left : FMath::Max(Left, Node->NodePosX + 300);
			First = NewStates.Contains(Node) ? FMath::Min(First, Depth[Node]) : First;
		}
	}
	TMap<int32, int32> Rows;
	for (const UEdGraphNode* Node : Order)
	{
		if (NewStates.Contains(Node))
		{
			UEdGraphNode* State = const_cast<UEdGraphNode*>(Node);
			const int32 Column = Depth[Node] - First;
			State->NodePosX = Left + Column * 300;
			State->NodePosY = Top + Rows.FindOrAdd(Column)++ * 150;
		}
	}
}

FString FClaireonAnimScript::Report() const
{
	return FString::Printf(TEXT("%d state(s) and %d transition(s) made, %d removed, %d graph(s) edited"), NewStates.Num(), NewTransitions, Removed, Graphs);
}
