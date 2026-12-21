// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

// Plain Unreal automation tests, they call the tools the same way an agent does
// Run them with test_run(testFilter="ClarionExtended")

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "ClaireonBlueprintHelpers.h"
#include "ClaireonModule.h"
#include "ClaireonServer.h"
#include "Tools/IClaireonTool.h"

#include "AssetToolsModule.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Subsystems/AssetEditorSubsystem.h"

/** Base of the Clarion Extended tests, works on Blueprints that never reach the disk */
class FClarionExtendedTestBase : public FAutomationTestBase
{
public:
	FClarionExtendedTestBase(const FString& InName, const bool bInComplexTask)
		: FAutomationTestBase(InName, bInComplexTask)
	{
	}

protected:
	/** Runs a tool by its name */
	IClaireonTool::FToolResult Call(const TCHAR* ToolName, const TSharedRef<FJsonObject>& Args)
	{
		const TSharedPtr<IClaireonTool> Tool = FModuleManager::GetModuleChecked<FClaireonModule>(TEXT("Claireon")).GetServer()->FindTool(ToolName);
		if (!TestNotNull(FString::Printf(TEXT("Tool %s"), ToolName), Tool.Get()))
		{
			IClaireonTool::FToolResult Missing;
			Missing.bIsError = true;
			return Missing;
		}
		return Tool->Execute(Args);
	}

	/** Makes an empty Actor Blueprint named after the test */
	bool MakeBlueprint()
	{
		AssetPath = TEXT("/Game/__MCPTests/Auto/BP_") + GetTestName();
		Cleanup();
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("parent_class"), TEXT("Actor"));
		const IClaireonTool::FToolResult Result = Call(TEXT("bp_create"), Args);
		if (Result.bIsError)
		{
			AddError(TEXT("bp_create: ") + Result.ErrorMessage);
			return false;
		}
		Blueprint = FindObject<UBlueprint>(nullptr, *(AssetPath + TEXT(".") + FPackageName::GetShortName(AssetPath)));
		return TestNotNull(TEXT("Blueprint"), Blueprint);
	}

	/** Closes and deletes the asset of the test, nothing was saved */
	void Cleanup()
	{
		Blueprint = nullptr;
		UObject* Asset = FindObject<UObject>(nullptr, *(AssetPath + TEXT(".") + FPackageName::GetShortName(AssetPath)));
		if (!Asset)
		{
			return;
		}
		if (Asset->IsA<UBlueprint>())
		{
			const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
			Args->SetStringField(TEXT("asset_path"), AssetPath);
			Call(TEXT("bp_close"), Args);
		}
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(Asset);
		ObjectTools::ForceDeleteObjects({ Asset }, /*ShowConfirmation=*/false);
	}

	IClaireonTool::FToolResult Apply(const TCHAR* Script, bool bCompile = false, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("compile"), bCompile);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(TEXT("bp_apply_delta"), Args);
	}

	/** Applies a script that has to work and compiles the result */
	bool ApplyOk(const TCHAR* Script)
	{
		const IClaireonTool::FToolResult Result = Apply(Script, /*bCompile=*/true);
		if (Result.bIsError)
		{
			AddError(TEXT("bp_apply_delta: ") + Result.ErrorMessage);
			return false;
		}
		return TestTrue(TEXT("Compiled: ") + Result.Summary, Result.Summary.Contains(TEXT("compiled: 0 error(s)")));
	}

	UEdGraph* EventGraph() const
	{
		return FBlueprintEditorUtils::FindEventGraph(Blueprint);
	}

	/** The first node of the class with this text in its title */
	template <class T>
	T* FindNode(const TCHAR* Title) const
	{
		for (UEdGraphNode* Node : EventGraph()->Nodes)
		{
			T* Typed = Cast<T>(Node);
			if (Typed && Typed->GetNodeTitle(ENodeTitleType::ListView).ToString().Contains(Title))
			{
				return Typed;
			}
		}
		return nullptr;
	}

	bool IsLinked(const UEdGraphNode* From, const TCHAR* FromPin, const UEdGraphNode* To, const TCHAR* ToPin) const
	{
		const UEdGraphPin* Out = From ? From->FindPin(FromPin) : nullptr;
		return Out && To && Out->LinkedTo.ContainsByPredicate([&](const UEdGraphPin* Pin)
		{
			return Pin->GetOwningNode() == To && Pin->PinName == FName(ToPin);
		});
	}

	FString ReadText()
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("graph_name"), TEXT("EventGraph"));
		const IClaireonTool::FToolResult Result = Call(TEXT("bp_get_graph"), Args);
		const TArray<TSharedPtr<FJsonValue>>* Graphs = nullptr;
		if (Result.bIsError || !Result.Data->TryGetArrayField(TEXT("graphs"), Graphs) || Graphs->IsEmpty())
		{
			AddError(TEXT("bp_get_graph: ") + Result.ErrorMessage);
			return FString();
		}
		return (*Graphs)[0]->AsObject()->GetStringField(TEXT("text"));
	}

	/** No two nodes share a spot and exec wires run left to right */
	void TestLayout()
	{
		const TArray<TObjectPtr<UEdGraphNode>>& Nodes = EventGraph()->Nodes;
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			for (int32 Other = Index + 1; Other < Nodes.Num(); ++Other)
			{
				// The least size of a node with a title and a pin row
				const bool bApart = FMath::Abs(Nodes[Index]->NodePosX - Nodes[Other]->NodePosX) >= 60
					|| FMath::Abs(Nodes[Index]->NodePosY - Nodes[Other]->NodePosY) >= 24;
				TestTrue(FString::Printf(TEXT("%s and %s do not overlap"), *Nodes[Index]->GetName(), *Nodes[Other]->GetName()), bApart);
			}
			for (const UEdGraphPin* Pin : Nodes[Index]->Pins)
			{
				if (Pin->Direction != EGPD_Output || Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec)
				{
					continue;
				}
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
				{
					// The wire that ends a loop runs back to it
					if (Linked->PinName == TEXT("Break"))
					{
						continue;
					}
					TestTrue(FString::Printf(TEXT("%s is right of %s"), *Linked->GetOwningNode()->GetName(), *Nodes[Index]->GetName()),
						Linked->GetOwningNode()->NodePosX > Nodes[Index]->NodePosX);
				}
			}
		}
	}

	FString AssetPath;
	UBlueprint* Blueprint = nullptr;
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptEventsTest, FClarionExtendedTestBase, "ClarionExtended.Script.Events",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptEventsTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"e = event ReceiveBeginPlay\n"
		"h = event TakeHit in=Amount:float,Who:Actor\n"
		"a = event Alone\n"
		"p = KismetSystemLibrary.PrintString\n"
		"h -> p\n"
		"h.Who -> p.InString")))
	{
		return false;
	}
	const UK2Node_CustomEvent* Hit = FindNode<UK2Node_CustomEvent>(TEXT("TakeHit"));
	if (TestNotNull(TEXT("Event with parameters"), Hit))
	{
		TestNotNull(TEXT("Amount pin"), Hit->FindPin(TEXT("Amount")));
		TestNotNull(TEXT("Who pin"), Hit->FindPin(TEXT("Who")));
	}
	TestNotNull(TEXT("Event without parameters"), FindNode<UK2Node_CustomEvent>(TEXT("Alone")));
	const UK2Node_Event* BeginPlay = FindNode<UK2Node_Event>(TEXT("BeginPlay"));
	TestTrue(TEXT("BeginPlay is an override"), BeginPlay && BeginPlay->bOverrideFunction);

	const IClaireonTool::FToolResult Typo = Apply(TEXT("x = event ReceiveBegnPlay"), /*bCompile=*/false, /*bDryRun=*/true);
	TestTrue(TEXT("A misspelled event is reported"), Typo.Warnings.ContainsByPredicate([](const FString& Text) { return Text.Contains(TEXT("ReceiveBegnPlay")); }));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptNamesTest, FClarionExtendedTestBase, "ClarionExtended.Script.FunctionNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptNamesTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"func Helper in=X:int\n"
		"e = event Go\n"
		"d = Delay\n"
		"a = Helper\n"
		"b = self.Helper\n"
		"e -> d -> a -> b")))
	{
		return false;
	}
	int32 Helpers = 0;
	int32 Delays = 0;
	for (const UEdGraphNode* Node : EventGraph()->Nodes)
	{
		const UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node);
		Helpers += CallNode && CallNode->FunctionReference.GetMemberName() == TEXT("Helper") && CallNode->FunctionReference.IsSelfContext();
		Delays += CallNode && CallNode->FunctionReference.GetMemberName() == TEXT("Delay");
	}
	TestEqual(TEXT("Calls of the own function"), Helpers, 2);
	TestEqual(TEXT("Delay nodes"), Delays, 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptMacroTest, FClarionExtendedTestBase, "ClarionExtended.Script.MacroChain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptMacroTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"var Items int container_type=array\n"
		"e = event Go\n"
		"loop = ForEachLoop\n"
		"i = get Items\n"
		"p = KismetSystemLibrary.PrintString\n"
		"i -> loop.Array\n"
		"e -> loop -> p")))
	{
		return false;
	}
	const UEdGraphNode* Loop = FindNode<UEdGraphNode>(TEXT("For Each Loop"));
	TestTrue(TEXT("Event runs the loop"), IsLinked(FindNode<UK2Node_CustomEvent>(TEXT("Go")), TEXT("then"), Loop, TEXT("Exec")));
	TestTrue(TEXT("Loop body runs the call"), IsLinked(Loop, TEXT("LoopBody"), FindNode<UK2Node_CallFunction>(TEXT("Print String")), TEXT("execute")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptWildcardTest, FClarionExtendedTestBase, "ClarionExtended.Script.WildcardDefault",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptWildcardTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"var Items int container_type=array\n"
		"e = event Go\n"
		"i = get Items\n"
		"add = KismetArrayLibrary.Array_Add\n"
		"add.NewItem = 5\n"
		"i -> add.TargetArray\n"
		"e -> add")))
	{
		return false;
	}
	const UEdGraphNode* Add = FindNode<UK2Node_CallFunction>(TEXT("Add"));
	const UEdGraphPin* Item = Add ? Add->FindPin(TEXT("NewItem")) : nullptr;
	TestTrue(TEXT("NewItem is 5"), Item && Item->DefaultValue == TEXT("5"));

	const IClaireonTool::FToolResult Untyped = Apply(TEXT("add = KismetArrayLibrary.Array_Add\nadd.NewItem = 5"));
	TestTrue(TEXT("A pin without a type is refused"), Untyped.bIsError && Untyped.ErrorMessage.Contains(TEXT("script line 2")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptVariablesTest, FClarionExtendedTestBase, "ClarionExtended.Script.Variables",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptVariablesTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("var Health real default_value=100\nvar Shown int instance_editable=true")))
	{
		return false;
	}
	const FBPVariableDescription* Health = Blueprint->NewVariables.FindByPredicate([](const FBPVariableDescription& Var) { return Var.VarName == TEXT("Health"); });
	const FBPVariableDescription* Shown = Blueprint->NewVariables.FindByPredicate([](const FBPVariableDescription& Var) { return Var.VarName == TEXT("Shown"); });
	if (TestNotNull(TEXT("Health"), Health) && TestNotNull(TEXT("Shown"), Shown))
	{
		TestEqual(TEXT("real is a float type"), Health->VarType.PinCategory, UEdGraphSchema_K2::PC_Real);
		TestTrue(TEXT("Not editable on instances by default"), (Health->PropertyFlags & CPF_DisableEditOnInstance) != 0);
		TestFalse(TEXT("Editable on instances when asked"), (Shown->PropertyFlags & CPF_DisableEditOnInstance) != 0);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptRollbackTest, FClarionExtendedTestBase, "ClarionExtended.Script.Rollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptRollbackTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("e = event Go\nd = Delay\ne -> d")))
	{
		return false;
	}
	const FString Before = ReadText();
	const int32 NodesBefore = EventGraph()->Nodes.Num();

	const IClaireonTool::FToolResult Failed = Apply(TEXT("var Extra int\na = Delay\nb = Delay\na -> b.NoSuchPin"));
	TestTrue(TEXT("The script fails"), Failed.bIsError);
	TestTrue(TEXT("The error names the script line: ") + Failed.ErrorMessage, Failed.ErrorMessage.Contains(TEXT("script line 4")));
	TestEqual(TEXT("Node count after a failed script"), EventGraph()->Nodes.Num(), NodesBefore);
	TestTrue(TEXT("No variable after a failed script"), Blueprint->NewVariables.IsEmpty());

	const IClaireonTool::FToolResult Dry = Apply(TEXT("var Extra int\na = Delay"), /*bCompile=*/false, /*bDryRun=*/true);
	TestFalse(TEXT("The dry run passes"), Dry.bIsError);
	TestEqual(TEXT("Node count after a dry run"), EventGraph()->Nodes.Num(), NodesBefore);
	TestTrue(TEXT("No variable after a dry run"), Blueprint->NewVariables.IsEmpty());
	TestEqual(TEXT("Graph text"), ReadText(), Before);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptGettersTest, FClarionExtendedTestBase, "ClarionExtended.Script.Getters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptGettersTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"var Count int\n"
		"g = get Count @-3000,2000\n"
		"e = event Go\n"
		"p = KismetSystemLibrary.PrintString\n"
		"t = KismetStringLibrary.Conv_IntToString\n"
		"e -> p\n"
		"g -> t.InInt\n"
		"t -> p.InString")))
	{
		return false;
	}
	TArray<UK2Node_VariableGet*> Getters;
	EventGraph()->GetNodesOfClass(Getters);
	TestEqual(TEXT("The written getter is the only one"), Getters.Num(), 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptExpressionsTest, FClarionExtendedTestBase, "ClarionExtended.Script.Expressions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptExpressionsTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"var Health real default_value=100\n"
		"var Dead bool\n"
		"var Count int\n"
		"var Mode ENetRole\n"
		"e = event Go\n"
		"b = Branch\n"
		"  Condition <- Health * 0.5 <= 10 and not Dead and Count % 2 == 0 and Mode == ROLE_Authority\n"
		"p = PrintString\n"
		"p.InString <- \"Left \" + Conv_IntToString(Count - 1)\n"
		"p.Duration <- GetActorLocation().Z\n"
		"e -> b -> p")))
	{
		return false;
	}
	const UEdGraphNode* Branch = FindNode<UEdGraphNode>(TEXT("Branch"));
	const UEdGraphPin* Condition = Branch ? Branch->FindPin(TEXT("Condition")) : nullptr;
	if (TestTrue(TEXT("The condition is wired"), Condition && Condition->LinkedTo.Num() == 1))
	{
		int32 Inputs = 0;
		for (const UEdGraphPin* Pin : Condition->LinkedTo[0]->GetOwningNode()->Pins)
		{
			Inputs += Pin->Direction == EGPD_Input && !Pin->bHidden && Pin->LinkedTo.Num() == 1;
		}
		TestEqual(TEXT("One AND node takes all four values"), Inputs, 4);
	}
	const UEdGraphNode* Print = FindNode<UK2Node_CallFunction>(TEXT("Print String"));
	TestTrue(TEXT("Text and duration are wired"), Print && Print->FindPin(TEXT("InString"))->LinkedTo.Num() == 1 && Print->FindPin(TEXT("Duration"))->LinkedTo.Num() == 1);

	const IClaireonTool::FToolResult Bad = Apply(TEXT("p = PrintString\np.InString <- Health +"));
	TestTrue(TEXT("A cut expression is refused: ") + Bad.ErrorMessage, Bad.bIsError && Bad.ErrorMessage.Contains(TEXT("script line 2")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptBlocksTest, FClarionExtendedTestBase, "ClarionExtended.Script.Blocks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptBlocksTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"var Health real default_value=100\n"
		"var Dead bool\n"
		"var Targets Actor container_type=array\n"
		"event TakeHit(Amount: float, Who: Actor):\n"
		"    if Dead:\n"
		"        return\n"
		"    Health -= Amount\n"
		"    if Health <= 0:\n"
		"        Dead = true\n"
		"        PrintString(\"dead\", Duration=5)\n"
		"    elif Health < 20:   # low\n"
		"        PrintString(\"low\")\n"
		"    else:\n"
		"        Delay(0.2)\n"
		"    let where = Who.GetActorLocation()\n"
		"    SetActorLocation(where)\n"
		"\n"
		"event Clean():\n"
		"    for item, i in Targets:\n"
		"        if IsValid(item):\n"
		"            item.SetActorHiddenInGame(true)\n"
		"        elif i > 5:\n"
		"            break\n"
		"    for n in 0 to 3:\n"
		"        PrintString(Conv_IntToString(n))\n"
		"    let me = Cast(Pawn, Array_Get(Targets, 0))\n"
		"    TakeHit(5, me)\n"
		"    PrintString(\"done\")\n")))
	{
		return false;
	}
	const UEdGraphNode* Location = FindNode<UK2Node_CallFunction>(TEXT("Set Actor Location"));
	const UEdGraphPin* Run = Location ? Location->FindPin(UEdGraphSchema_K2::PN_Execute) : nullptr;
	TestTrue(TEXT("All three branches go on to the same call"), Run && Run->LinkedTo.Num() == 3);
	const UEdGraphNode* Loop = FindNode<UEdGraphNode>(TEXT("For Each Loop with Break"));
	const UEdGraphPin* Break = Loop ? Loop->FindPin(TEXT("Break")) : nullptr;
	TestTrue(TEXT("break is wired"), Break && Break->LinkedTo.Num() == 1);
	TestLayout();

	const IClaireonTool::FToolResult Again = Apply(TEXT("event Other():\n    Delay(1)\n   PrintString(\"x\")"));
	TestTrue(TEXT("A wrong indent is refused: ") + Again.ErrorMessage, Again.bIsError && Again.ErrorMessage.Contains(TEXT("script line 3")));
	const IClaireonTool::FToolResult Lost = Apply(TEXT("event Other():\n    return\n    Delay(1)"));
	TestTrue(TEXT("A line after return is refused: ") + Lost.ErrorMessage, Lost.bIsError && Lost.ErrorMessage.Contains(TEXT("script line 3")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptFunctionBodyTest, FClarionExtendedTestBase, "ClarionExtended.Script.FunctionBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptFunctionBodyTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint())
	{
		return false;
	}
	const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("asset_path"), AssetPath);
	Args->SetStringField(TEXT("graph_name"), TEXT("Heal"));
	Args->SetBoolField(TEXT("compile"), true);
	Args->SetStringField(TEXT("script"), TEXT(
		"var Health real\n"
		"func Heal in=Amount:real out=Ok:bool,Left:real\n"
		"body:\n"
		"    if Amount <= 0:\n"
		"        return false, 0\n"
		"    Health += Amount\n"
		"    return Ok=true, Left=100 - Health"));
	const IClaireonTool::FToolResult Result = Call(TEXT("bp_apply_delta"), Args);
	TestTrue(TEXT("The function is filled: ") + Result.ErrorMessage + Result.Summary, !Result.bIsError && Result.Summary.Contains(TEXT("compiled: 0 error(s), 0 warning(s)")));
	int32 Returns = 0;
	for (const UEdGraph* Function : Blueprint->FunctionGraphs)
	{
		for (const UEdGraphNode* Node : Function->Nodes)
		{
			Returns += Function->GetName() == TEXT("Heal") && Node->IsA<UK2Node_FunctionResult>() && Node->FindPin(UEdGraphSchema_K2::PN_Execute)->LinkedTo.Num() == 1;
		}
	}
	TestEqual(TEXT("Return nodes that run"), Returns, 2);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptAsyncTest, FClarionExtendedTestBase, "ClarionExtended.Script.AsyncActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptAsyncTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("e = event Go\na = AsyncLoadPrimaryAsset\np = PrintString\ne -> a\na.Completed -> p")))
	{
		return false;
	}
	// The listener comes with an optional plugin
	if (!FindFirstObject<UClass>(TEXT("K2Node_AsyncAction_ListenForGameplayMessages")))
	{
		return true;
	}
	if (ApplyOk(TEXT("l = ListenForGameplayMessages\nl.PayloadType = Vector\nh = event Listen\nh -> l")))
	{
		const UEdGraphNode* Listener = nullptr;
		for (const UEdGraphNode* Node : EventGraph()->Nodes)
		{
			Listener = Node->GetClass()->GetName() == TEXT("K2Node_AsyncAction_ListenForGameplayMessages") ? Node : Listener;
		}
		const UEdGraphPin* Payload = Listener ? Listener->FindPin(TEXT("Payload")) : nullptr;
		TestTrue(TEXT("The payload has the type of PayloadType"), Payload && Payload->PinType.PinSubCategoryObject == TBaseStructure<FVector>::Get());
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionLayoutPiecesTest, FClarionExtendedTestBase, "ClarionExtended.Layout.NewPieces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionLayoutPiecesTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("e = event ReceiveBeginPlay\nd = Delay\np = KismetSystemLibrary.PrintString\ne -> d -> p")))
	{
		return false;
	}
	TMap<UEdGraphNode*, FIntPoint> Old;
	int32 Bottom = MIN_int32;
	for (UEdGraphNode* Node : EventGraph()->Nodes)
	{
		Old.Add(Node, FIntPoint(Node->NodePosX, Node->NodePosY));
		Bottom = FMath::Max(Bottom, Node->NodePosY);
	}

	if (!ApplyOk(TEXT("h = event TakeHit in=Amount:float\nq = Delay\nh -> q\nh.Amount -> q.Duration")) || !ApplyOk(TEXT("a = event Alone")) || !ApplyOk(TEXT("f = event Fixed @1500,-600")))
	{
		return false;
	}
	for (const TPair<UEdGraphNode*, FIntPoint>& Pair : Old)
	{
		TestEqual(Pair.Key->GetName() + TEXT(" stays in place"), FIntPoint(Pair.Key->NodePosX, Pair.Key->NodePosY), Pair.Value);
	}
	const UEdGraphNode* Hit = FindNode<UK2Node_CustomEvent>(TEXT("TakeHit"));
	const UEdGraphNode* Alone = FindNode<UK2Node_CustomEvent>(TEXT("Alone"));
	const UEdGraphNode* Fixed = FindNode<UK2Node_CustomEvent>(TEXT("Fixed"));
	if (TestTrue(TEXT("All events are there"), Hit && Alone && Fixed))
	{
		TestTrue(TEXT("A new piece starts below the old nodes"), Hit->NodePosY > Bottom);
		TestTrue(TEXT("A lone node starts below the last piece"), Alone->NodePosY > Hit->NodePosY);
		TestEqual(TEXT("A given position is kept"), FIntPoint(Fixed->NodePosX, Fixed->NodePosY), FIntPoint(1500, -600));
	}
	TestLayout();
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionLayoutGraphTest, FClarionExtendedTestBase, "ClarionExtended.Layout.Graph",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionLayoutGraphTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"var Health real default_value=100\n"
		"var Dead bool\n"
		"h = event TakeHit in=Amount:float\n"
		"b = Branch\n"
		"dead = get Dead\n"
		"cur = get Health\n"
		"sub = KismetMathLibrary.Subtract_DoubleDouble\n"
		"s = set Health\n"
		"b2 = Branch\n"
		"le = KismetMathLibrary.LessEqual_DoubleDouble\n"
		"now = get Health\n"
		"die = set Dead\n"
		"die.Dead = true\n"
		"p1 = KismetSystemLibrary.PrintString\n"
		"p2 = KismetSystemLibrary.PrintString\n"
		"w = Delay\n"
		"h -> b\n"
		"dead -> b.Condition\n"
		"b.else -> s\n"
		"b.then -> p2\n"
		"cur -> sub.A\n"
		"h.Amount -> sub.B\n"
		"sub -> s.Health\n"
		"s -> b2\n"
		"now -> le.A\n"
		"le -> b2.Condition\n"
		"b2.then -> die -> p1\n"
		"b2.else -> w")))
	{
		return false;
	}
	TestLayout();
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionReadPasteTest, FClarionExtendedTestBase, "ClarionExtended.Read.PasteBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionReadPasteTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT(
		"var Count int\n"
		"e = event Go in=Text:string\n"
		"d = Delay\n"
		"d.Duration = 0.5\n"
		"p = KismetSystemLibrary.PrintString\n"
		"e -> d -> p\n"
		"e.Text -> p.InString")))
	{
		return false;
	}
	const FString Before = ReadText();
	TestTrue(TEXT("The text shows the set value"), Before.Contains(TEXT("Duration = 0.5")));
	const IClaireonTool::FToolResult Result = Apply(*Before);
	TestFalse(TEXT("The text is a valid script: ") + Result.ErrorMessage, Result.bIsError);
	TestEqual(TEXT("Pasting it back changes nothing"), ReadText(), Before);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionReadExpressionsTest, FClarionExtendedTestBase, "ClarionExtended.Read.Expressions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionReadExpressionsTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const FString Condition = TEXT("Condition <- (Health - Armor) * 0.5 <= 10 and not (Dead or Count == 3) and Target.GetActorLocation().Z > -5");
	if (!MakeBlueprint() || !ApplyOk(*(FString(TEXT(
		"var Health real\n"
		"var Armor real\n"
		"var Dead bool\n"
		"var Count int\n"
		"var Target Actor\n"
		"e = event Go in=Amount:float,Who:Actor\n"
		"b = Branch\n  ")) + Condition + TEXT(
		"\np = PrintString\n"
		"p.InString <- Conv_IntToString(Count - 1)\n"
		"e -> b -> p\n"
		"o = event Other\n"
		"d = Delay\n"
		"o -> d"))))
	{
		return false;
	}
	const FString Before = ReadText();
	TestTrue(TEXT("The condition reads as it was written: ") + Before, Before.Contains(Condition));
	TestTrue(TEXT("Event parameters are shown"), Before.Contains(TEXT("custom_event=Go in=Amount:float,Who:Actor")));
	const int32 NodesBefore = EventGraph()->Nodes.Num();
	const IClaireonTool::FToolResult Same = Apply(*Before);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Pasting it back adds no nodes"), EventGraph()->Nodes.Num(), NodesBefore);
	TestEqual(TEXT("Pasting it back changes nothing"), ReadText(), Before);

	const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("asset_path"), AssetPath);
	Args->SetStringField(TEXT("event"), TEXT("Other"));
	const IClaireonTool::FToolResult One = Call(TEXT("bp_get_graph"), Args);
	const FString OneText = One.bIsError ? One.ErrorMessage : One.Data->GetArrayField(TEXT("graphs"))[0]->AsObject()->GetStringField(TEXT("text"));
	TestTrue(TEXT("Only the asked event is read: ") + OneText, OneText.Contains(TEXT("Delay")) && !OneText.Contains(TEXT("Branch")));

	// The whole graph again from its text alone
	FString Clear = TEXT("del");
	for (const UEdGraphNode* Node : EventGraph()->Nodes)
	{
		Clear += TEXT(" ") + Node->NodeGuid.ToString(EGuidFormats::Digits);
	}
	if (ApplyOk(*Clear) && TestEqual(TEXT("Nodes left"), EventGraph()->Nodes.Num(), 0) && ApplyOk(*Before))
	{
		TestEqual(TEXT("Node count of the copy"), EventGraph()->Nodes.Num(), NodesBefore);
		TestTrue(TEXT("The copy has the condition"), ReadText().Contains(Condition));
		const UEdGraphNode* Branch = FindNode<UEdGraphNode>(TEXT("Branch"));
		const FString Replace = Branch->NodeGuid.ToString(EGuidFormats::Digits) + TEXT(".Condition <- Dead");
		if (ApplyOk(*Replace))
		{
			// Go, Branch, Dead, Print String with its text, Other, Delay
			TestTrue(TEXT("The old expression is gone: ") + ReadText(), !ReadText().Contains(TEXT("Armor")));
			TestTrue(TEXT("The new one is there"), ReadText().Contains(TEXT("Condition <- Dead")));
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionErrorCodesTest, FClarionExtendedTestBase, "ClarionExtended.Script.ErrorCodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionErrorCodesTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("var Health real default_value=10\nx = event Go\np = PrintString\nx -> p")))
	{
		return false;
	}
	const FString Before = ReadText();
	const TPair<const TCHAR*, const TCHAR*> Cases[] = {
		{ TEXT("b = Branch\nb.Nope = 1"), TEXT("[unknown-pin] script line 2") },
		{ TEXT("b = Branch\nb -> Nowhere"), TEXT("[unknown-node] script line 2") },
		{ TEXT("b = Branch\nk = KismetSystemLibrary.NoSuchThing"), TEXT("[unknown-function] script line 2") },
		{ TEXT("delvar Nope"), TEXT("[unknown-variable]") },
		{ TEXT("s = GetActorLocation\nb = Branch\ns.ReturnValue -> b.Condition"), TEXT("[bad-link] script line 3") },
		{ TEXT("event Bad():\n    Delay(1"), TEXT("[syntax] script line 2") },
		{ TEXT("default NoProperty = 1"), TEXT("[bad-default] script line 1") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Case : Cases)
	{
		const IClaireonTool::FToolResult Result = Apply(Case.Key);
		TestTrue(FString::Printf(TEXT("%s: %s"), Case.Value, *Result.ErrorMessage), Result.bIsError && Result.ErrorMessage.StartsWith(Case.Value));
	}
	TestEqual(TEXT("Failed scripts change nothing"), ReadText(), Before);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionRevisionTest, FClarionExtendedTestBase, "ClarionExtended.Script.Revision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionRevisionTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint())
	{
		return false;
	}
	const auto Edit = [this](const TCHAR* Script, const FString& Revision)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		if (!Revision.IsEmpty())
		{
			Args->SetStringField(TEXT("revision"), Revision);
		}
		return Call(TEXT("bp_apply_delta"), Args);
	};
	const IClaireonTool::FToolResult First = Edit(TEXT("p = PrintString"), FString());
	if (!TestFalse(TEXT("First edit: ") + First.ErrorMessage, First.bIsError))
	{
		return false;
	}
	const FString Old = First.Data->GetStringField(TEXT("revision"));
	const TSharedRef<FJsonObject> ReadArgs = MakeShared<FJsonObject>();
	ReadArgs->SetStringField(TEXT("asset_path"), AssetPath);
	ReadArgs->SetStringField(TEXT("graph_name"), TEXT("EventGraph"));
	const IClaireonTool::FToolResult Read = Call(TEXT("bp_get_graph"), ReadArgs);
	TestEqual(TEXT("A read gives the same revision"), Read.Data->GetArrayField(TEXT("graphs"))[0]->AsObject()->GetStringField(TEXT("revision")), Old);

	// Somebody changes a value by hand
	FindNode<UK2Node_CallFunction>(TEXT("Print String"))->FindPinChecked(TEXT("InString"))->DefaultValue = TEXT("By hand");
	const IClaireonTool::FToolResult Stale = Edit(TEXT("d = Delay"), Old);
	TestTrue(TEXT("An old revision is refused: ") + Stale.ErrorMessage, Stale.bIsError && Stale.ErrorMessage.StartsWith(TEXT("[stale-graph]")));
	const IClaireonTool::FToolResult Fresh = Edit(TEXT("d = Delay"), ClaireonBlueprintHelpers::GraphRevision(EventGraph()));
	TestFalse(TEXT("The current one is accepted: ") + Fresh.ErrorMessage, Fresh.bIsError);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionManyAssetsTest, FClarionExtendedTestBase, "ClarionExtended.Script.ManyAssets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionManyAssetsTest::RunTest(const FString& Parameters)
{
	// Two Blueprints, AssetPath switches between them
	const auto Use = [this](const TCHAR* Suffix)
	{
		AssetPath = TEXT("/Game/__MCPTests/Auto/BP_Many") + FString(Suffix);
	};
	ON_SCOPE_EXIT
	{
		for (const TCHAR* Suffix : { TEXT("A"), TEXT("B") })
		{
			Use(Suffix);
			Cleanup();
		}
	};
	TArray<UBlueprint*> Made;
	for (const TCHAR* Suffix : { TEXT("A"), TEXT("B") })
	{
		Use(Suffix);
		Cleanup();
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("parent_class"), TEXT("Actor"));
		const IClaireonTool::FToolResult Created = Call(TEXT("bp_create"), Args);
		if (!TestFalse(TEXT("bp_create: ") + Created.ErrorMessage, Created.bIsError))
		{
			return false;
		}
		TestTrue(TEXT("bp_create answers with a short status: ") + Created.Summary, Created.Summary.Len() < 300);
		Made.Add(FindObject<UBlueprint>(nullptr, *(AssetPath + TEXT(".") + FPackageName::GetShortName(AssetPath))));
	}
	const auto Edit = [this](const TCHAR* Script)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("compile"), true);
		return Call(TEXT("bp_apply_delta"), Args);
	};
	const auto NodeCount = [&Made](int32 Index) { return FBlueprintEditorUtils::FindEventGraph(Made[Index])->Nodes.Num(); };

	const IClaireonTool::FToolResult Wrong = Edit(TEXT("asset /Game/__MCPTests/Auto/BP_ManyA\np = PrintString\nasset /Game/__MCPTests/Auto/BP_ManyB\nq = Delay\nq.Nope = 1"));
	TestTrue(TEXT("The line number counts the whole script: ") + Wrong.ErrorMessage, Wrong.bIsError && Wrong.ErrorMessage.Contains(TEXT("script line 5")));
	TestEqual(TEXT("A mistake in the second asset leaves the first alone"), NodeCount(0), 0);

	const IClaireonTool::FToolResult Right = Edit(TEXT("asset /Game/__MCPTests/Auto/BP_ManyA, /Game/__MCPTests/Auto/BP_ManyB\ndefault InitialLifeSpan = 7\np = PrintString\nasset /Game/__MCPTests/Auto/BP_ManyB\nq = Delay"));
	if (TestFalse(TEXT("Both are edited: ") + Right.ErrorMessage, Right.bIsError))
	{
		TestEqual(TEXT("Nodes in A"), NodeCount(0), 1);
		TestEqual(TEXT("Nodes in B"), NodeCount(1), 2);
		for (const UBlueprint* Each : Made)
		{
			TestEqual(TEXT("Class default"), Each->GeneratedClass->GetDefaultObject<AActor>()->InitialLifeSpan, 7.0f);
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionSaveTest, FClarionExtendedTestBase, "ClarionExtended.Script.Save",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionSaveTest::RunTest(const FString& Parameters)
{
	if (!MakeBlueprint())
	{
		return false;
	}
	const FString FileName = FPackageName::LongPackageNameToFilename(AssetPath, FPackageName::GetAssetPackageExtension());
	ON_SCOPE_EXIT
	{
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FileName, false);
		Cleanup();
		IFileManager::Get().Delete(*FileName, /*RequireExists=*/false, /*EvenReadOnly=*/true);
	};
	const auto Save = [this](const TCHAR* Script)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("save"), true);
		return Call(TEXT("bp_apply_delta"), Args);
	};
	const IClaireonTool::FToolResult First = Save(TEXT("p = PrintString"));
	TestTrue(TEXT("Saved: ") + First.Summary + First.ErrorMessage, !First.bIsError && First.Data->GetBoolField(TEXT("saved")) && IFileManager::Get().FileExists(*FileName));
	TestFalse(TEXT("The package is clean"), Blueprint->GetPackage()->IsDirty());

	// A read-only file nobody can check out, the edit stays and the answer says why it is not saved
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FileName, true);
	const IClaireonTool::FToolResult Second = Save(TEXT("d = Delay"));
	TestTrue(TEXT("Not saved: ") + Second.Summary, !Second.bIsError && !Second.Data->GetBoolField(TEXT("saved")) && Second.Summary.Contains(TEXT("NOT saved")));
	TestEqual(TEXT("The edit itself is there"), EventGraph()->Nodes.Num(), 2);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionReadInPIETest, FClarionExtendedTestBase, "ClarionExtended.Read.WhilePlaying",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionReadInPIETest::RunTest(const FString& Parameters)
{
	FClaireonServer* Server = FModuleManager::GetModuleChecked<FClaireonModule>(TEXT("Claireon")).GetServer();
	for (const TCHAR* Name : { TEXT("python_execute"), TEXT("bp_get_graph"), TEXT("bp_inspect_node"), TEXT("bp_list_graphs"), TEXT("bp_get_state"), TEXT("bp_search"),
		TEXT("bp_get_properties"), TEXT("bp_get_component_details"), TEXT("behaviortree_inspect"), TEXT("level_sequence_inspect"), TEXT("uobject_inspect"), TEXT("log_tail") })
	{
		const TSharedPtr<IClaireonTool> Tool = Server->FindTool(Name);
		if (TestNotNull(Name, Tool.Get()))
		{
			TestFalse(FString::Printf(TEXT("%s is refused while the game runs"), Name), Tool->RequiresNoPIE());
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionPythonStateTest, FClarionExtendedTestBase, "ClarionExtended.Tools.PythonState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionPythonStateTest::RunTest(const FString& Parameters)
{
	const auto Run = [this](const TCHAR* Code)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("code"), Code);
		Args->SetBoolField(TEXT("quiet"), true);
		return Call(TEXT("python_execute"), Args);
	};
	Run(TEXT("import math\nclarion_values = {'a': [1, 2]}\nclarion_actor_class = [unreal.Vector(1, 2, 3)]\ndef clarion_twice(x):\n    return math.floor(x) * 2"));
	const IClaireonTool::FToolResult Next = Run(TEXT("print('sum', sum(clarion_values['a']) + clarion_twice(4.5), 'clarion_actor_class' in globals())"));
	TestTrue(TEXT("Plain values, imports and functions stay, Unreal ones do not: ") + Next.Logs, Next.Logs.Contains(TEXT("sum 11 False")));
	Run(TEXT("del clarion_values, clarion_twice"));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionToolHelpTest, FClarionExtendedTestBase, "ClarionExtended.Tools.ShortHelp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionToolHelpTest::RunTest(const FString& Parameters)
{
	const auto Help = [this](const TCHAR* Tool)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("tool_name"), Tool);
		return Call(TEXT("tool_search"), Args).Data->GetObjectField(TEXT("tool"))->GetStringField(TEXT("text"));
	};
	const FString Read = Help(TEXT("bp_get_graph"));
	TestTrue(FString::Printf(TEXT("bp_get_graph help is short: %d"), Read.Len()), Read.Len() < 6000 && Read.Contains(TEXT("- event:")));
	const FString Edit = Help(TEXT("bp_apply_delta"));
	TestTrue(TEXT("The script syntax is there in full, the arrays are not"), Edit.Contains(TEXT("asset /Game/A")) && !Edit.Contains(TEXT("- pin_defaults:")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionInspectTest, FClarionExtendedTestBase, "ClarionExtended.Tools.InspectAndSaveGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionInspectTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("var Kept int save_game=true default_value=4\nvar Other int")))
	{
		return false;
	}
	const auto IsSaved = [this](const TCHAR* Name) { return (Blueprint->GeneratedClass->FindPropertyByName(Name)->PropertyFlags & CPF_SaveGame) != 0; };
	TestTrue(TEXT("save_game=true in a script"), IsSaved(TEXT("Kept")) && !IsSaved(TEXT("Other")));
	const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("asset_path"), AssetPath);
	Args->SetStringField(TEXT("variable_name"), TEXT("Other"));
	Args->SetBoolField(TEXT("save_game"), true);
	const IClaireonTool::FToolResult Set = Call(TEXT("bp_set_variable_properties"), Args);
	ApplyOk(TEXT("p = PrintString"));
	TestTrue(TEXT("save_game on an old variable ") + Set.ErrorMessage, IsSaved(TEXT("Other")));

	const TSharedRef<FJsonObject> InspectArgs = MakeShared<FJsonObject>();
	InspectArgs->SetStringField(TEXT("object_path"), Blueprint->GeneratedClass->GetDefaultObject()->GetPathName());
	InspectArgs->SetStringField(TEXT("filter"), TEXT("kept"));
	const IClaireonTool::FToolResult Inspected = Call(TEXT("uobject_inspect"), InspectArgs);
	TestEqual(TEXT("A filter ignores case and gives values"), Inspected.Data->GetStringField(TEXT("text")), FString(TEXT("Kept = 4\n")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionSearchTest, FClarionExtendedTestBase, "ClarionExtended.Read.Search",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionSearchTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("e = event QuiteUniqueEventName")))
	{
		return false;
	}
	const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("query"), TEXT("QuiteUniqueEventName"));
	Args->SetStringField(TEXT("asset_path"), AssetPath);
	const IClaireonTool::FToolResult Result = Call(TEXT("bp_search"), Args);
	TestFalse(TEXT("bp_search: ") + Result.ErrorMessage, Result.bIsError);
	FString Text;
	TestTrue(TEXT("The event is found in an unsaved Blueprint: ") + Result.Summary,
		Result.Data.IsValid() && Result.Data->TryGetStringField(TEXT("text"), Text) && Text.Contains(TEXT("QuiteUniqueEventName")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionBehaviorTreeTest, FClarionExtendedTestBase, "ClarionExtended.BehaviorTree.SubNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionBehaviorTreeTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/BT_SubNodes");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	UBehaviorTree* Tree = Cast<UBehaviorTree>(FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("BT_SubNodes"), TEXT("/Game/__MCPTests/Auto"), UBehaviorTree::StaticClass(), nullptr));
	if (!TestNotNull(TEXT("Behavior Tree"), Tree))
	{
		return false;
	}
	// The editor makes the graph of a new tree
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Tree);
	UBehaviorTreeGraph* Graph = Cast<UBehaviorTreeGraph>(Tree->BTGraph);
	if (!TestTrue(TEXT("Tree graph with a root"), Graph && Graph->Nodes.Num() == 1))
	{
		return false;
	}

	const TSharedRef<FJsonObject> OpenArgs = MakeShared<FJsonObject>();
	OpenArgs->SetStringField(TEXT("asset_path"), AssetPath);
	const IClaireonTool::FToolResult Opened = Call(TEXT("behaviortree_open"), OpenArgs);
	if (Opened.bIsError)
	{
		AddError(TEXT("behaviortree_open: ") + Opened.ErrorMessage);
		return false;
	}
	const FString Session = Opened.Data->GetStringField(TEXT("session_id"));
	const auto Edit = [&](const TCHAR* Tool, const TCHAR* ClassField, const TCHAR* Class, const TCHAR* NodeField, const UEdGraphNode* Node)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("session_id"), Session);
		Args->SetStringField(ClassField, Class);
		Args->SetStringField(NodeField, Node->NodeGuid.ToString(EGuidFormats::DigitsWithHyphensLower));
		const IClaireonTool::FToolResult Result = Call(Tool, Args);
		TestFalse(FString::Printf(TEXT("%s: %s"), Tool, *Result.ErrorMessage), Result.bIsError);
	};
	Edit(TEXT("behaviortree_add_node"), TEXT("node_class"), TEXT("BTComposite_Selector"), TEXT("parent_node_id"), Graph->Nodes[0]);
	if (TestEqual(TEXT("Nodes after the selector"), Graph->Nodes.Num(), 2))
	{
		const UAIGraphNode* Selector = Cast<UAIGraphNode>(Graph->Nodes[1]);
		Edit(TEXT("behaviortree_add_service"), TEXT("service_class"), TEXT("BTService_DefaultFocus"), TEXT("node_id"), Selector);
		Edit(TEXT("behaviortree_add_decorator"), TEXT("decorator_class"), TEXT("BTDecorator_Blackboard"), TEXT("node_id"), Selector);
		TestEqual(TEXT("No loose copies in the graph"), Graph->Nodes.Num(), 2);
		TestEqual(TEXT("Sub nodes of the selector"), Selector->SubNodes.Num(), 2);
	}

	const TSharedRef<FJsonObject> CloseArgs = MakeShared<FJsonObject>();
	CloseArgs->SetStringField(TEXT("session_id"), Session);
	Call(TEXT("behaviortree_close"), CloseArgs);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
