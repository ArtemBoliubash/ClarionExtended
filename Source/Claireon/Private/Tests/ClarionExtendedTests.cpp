// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

// Plain Unreal automation tests, they call the tools the same way an agent does
// Run them with test_run(testFilter="ClarionExtended")

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "ClaireonBlueprintHelpers.h"
#include "ClaireonBridge.h"
#include "ClaireonModule.h"
#include "ClaireonSafeExec.h"
#include "ClaireonServer.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonScriptTransaction.h"
#include "Tools/ClaireonTool_ExecutePython.h"
#include "Tools/IClaireonTool.h"

#include "AssetToolsModule.h"
#include "Async/Async.h"
#include "HttpServerRequest.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundNode.h"
#include "BehaviorTreeGraph.h"
#include "BehaviorTreeGraphNode.h"
#include "BehaviorTreeGraphNode_Decorator.h"
#include "Dom/JsonObject.h"
#include "Engine/DataAsset.h"
#include "Layout/ClaireonBehaviorTreeLayout.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Internationalization/Regex.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "BlueprintEditorSettings.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Factories/MaterialFactoryNew.h"
#include "Factories/MaterialFunctionMaterialLayerFactory.h"
#include "Factories/MaterialInstanceConstantFactoryNew.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunctionMaterialLayer.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialExpression.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Components/StateTreeComponentSchema.h"
#include "Algo/Count.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/PointLight.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/TimelineTemplate.h"
#include "LevelSequence.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundFrontendDocument.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "MovieScene.h"
#include "MovieSceneSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneSpawnTrack.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "Chooser.h"
#include "Curves/CurveFloat.h"
#include "Curves/CurveLinearColor.h"
#include "Engine/CurveTable.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "ProxyAsset.h"
#include "ProxyTable.h"
#include "Factories/AnimBlueprintFactory.h"
#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeFactory.h"
#include "StateTreeState.h"
#include "UObject/StrongObjectPtr.h"
#include "WidgetBlueprint.h"
#include "Engine/DataTable.h"
#include "GameplayTagsManager.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "WidgetBlueprintFactory.h"
#include "Animation/BlendProfile.h"
#include "Animation/Skeleton.h"
#if WITH_GAMEPLAY_CAMERAS
#include "Core/CameraRigAsset.h"
#endif
#include "Editor/Transactor.h"
#include "Engine/SkeletalMeshSocket.h"
#include "EngineUtils.h"
#include "Landscape.h"
#include "LandscapeInfo.h"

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
		return ClaireonSafeExec::ExecuteTool(Tool.Get(), Args).ToolResult;
	}

	/** Runs a text script on the asset of the test */
	IClaireonTool::FToolResult RunScript(const TCHAR* ToolName, const FString& Script, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(ToolName, Args);
	}

	/** The text of the asset of the test */
	FString ReadScript(const TCHAR* ToolName)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(ToolName, Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	}

	/** Makes an empty asset, it never reaches the disk */
	template <class T>
	T* MakeAsset(const TCHAR* Path)
	{
		AssetPath = Path;
		Cleanup();
		return NewObject<T>(CreatePackage(Path), *FPackageName::GetShortName(AssetPath), RF_Public | RF_Standalone | RF_Transactional);
	}

	/** Makes an empty Actor Blueprint named after the test */
	bool MakeBlueprint(bool bPlaceholders = false)
	{
		AssetPath = TEXT("/Game/__MCPTests/Auto/BP_") + GetTestName();
		Cleanup();
		const TGuardValue<bool> Placeholders(GetMutableDefault<UBlueprintEditorSettings>()->bSpawnDefaultBlueprintNodes, bPlaceholders);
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

	/** The text with every hex id as '#id', two assets never have the same ones */
	static FString WithoutIds(const FString& Text)
	{
		FString Out;
		FRegexMatcher Match(FRegexPattern(TEXT("#[0-9a-f]{4,}(\\.[0-9a-f]{4,})?(?!\\w)")), Text);
		int32 From = 0;
		while (Match.FindNext())
		{
			Out += Text.Mid(From, Match.GetMatchBeginning() - From) + TEXT("#id");
			From = Match.GetMatchEnding();
		}
		return Out + Text.Mid(From);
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

	/** Titles of engine functions change between versions, their names do not */
	UK2Node_CallFunction* FindCall(const TCHAR* Function) const
	{
		for (UEdGraphNode* Node : EventGraph()->Nodes)
		{
			UK2Node_CallFunction* CallNode = Cast<UK2Node_CallFunction>(Node);
			if (CallNode && CallNode->FunctionReference.GetMemberName() == Function)
			{
				return CallNode;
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
	TestTrue(TEXT("Loop body runs the call"), IsLinked(Loop, TEXT("LoopBody"), FindCall(TEXT("PrintString")), TEXT("execute")));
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
	if (!MakeBlueprint() || !ApplyOk(TEXT("var Health real default_value=100\nvar Shown int instance_editable=true category=\"My stuff\"")))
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
		TestEqual(TEXT("Category"), Shown->Category.ToString(), FString(TEXT("My stuff")));
	}
	TestTrue(TEXT("Refused: unknown option"), Apply(TEXT("var Other int nope=1")).bIsError);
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

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptRecreatedTest, FClarionExtendedTestBase, "ClarionExtended.Script.RecreatedAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptRecreatedTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("e = event Go")))
	{
		return false;
	}
	// Deleted by hand, the session of the path stays open
	ObjectTools::ForceDeleteObjects({ Blueprint }, /*ShowConfirmation=*/false);
	Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), CreatePackage(*AssetPath), *FPackageName::GetShortName(AssetPath), BPTYPE_Normal);
	return TestNotNull(TEXT("New Blueprint"), Blueprint) && ApplyOk(TEXT("e = event Again")) && TestTrue(TEXT("The new asset is edited: ") + ReadText(), ReadText().Contains(TEXT("Again")));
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
	const UEdGraphNode* Print = FindCall(TEXT("PrintString"));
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
	if (MakeBlueprint() && ApplyOk(TEXT("s = K2Node_GetSubsystem subsystem_class=EnhancedInputWorldSubsystem")))
	{
		const TObjectPtr<UEdGraphNode>* Subsystem = EventGraph()->Nodes.FindByPredicate([](const UEdGraphNode* Node) { return Node->GetClass()->GetName() == TEXT("K2Node_GetSubsystem"); });
		const UEdGraphPin* Out = Subsystem ? (*Subsystem)->FindPin(UEdGraphSchema_K2::PN_ReturnValue) : nullptr;
		TestTrue(TEXT("The subsystem node returns its class"), Out && GetNameSafe(Out->PinType.PinSubCategoryObject.Get()) == TEXT("EnhancedInputWorldSubsystem"));
	}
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

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionLayoutFarEditsTest, FClarionExtendedTestBase, "ClarionExtended.Layout.FarEdits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionLayoutFarEditsTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	FString Chain = TEXT("event Go(bShort:bool):\n    if bShort:\n");
	for (int32 Index = 0; Index < 14; ++Index)
	{
		Chain += FString::Printf(TEXT("        PrintString(\"p%d\")\n"), Index);
	}
	Chain += TEXT("event Other:\n    PrintString(\"other\")\n");
	if (!MakeBlueprint() || !ApplyOk(*Chain))
	{
		return false;
	}
	const auto Print = [this](const FString& Text)
	{
		const TObjectPtr<UEdGraphNode>* Found = EventGraph()->Nodes.FindByPredicate([&Text](const UEdGraphNode* Node)
		{
			const UEdGraphPin* Pin = Node->FindPin(TEXT("InString"));
			return Pin && Pin->DefaultValue == Text;
		});
		return Found ? Found->Get() : nullptr;
	};
	const auto Places = [this]
	{
		TMap<UEdGraphNode*, FIntPoint> Out;
		for (UEdGraphNode* Node : EventGraph()->Nodes)
		{
			Out.Add(Node, FIntPoint(Node->NodePosX, Node->NodePosY));
		}
		return Out;
	};
	const auto IdOf = [&Print](const TCHAR* Text) { return Print(Text)->NodeGuid.ToString(EGuidFormats::Digits).Left(8); };

	// Two edits far from each other in one script push what is after them by about their own width
	const TMap<UEdGraphNode*, FIntPoint> Before = Places();
	if (!ApplyOk(*FString::Printf(TEXT("after %s.then:\n    PrintString(\"late\")\nafter %s.then:\n    PrintString(\"early\")"), *IdOf(TEXT("p12")), *IdOf(TEXT("p1")))))
	{
		return false;
	}
	TestLayout();
	for (const TPair<UEdGraphNode*, FIntPoint>& Entry : Before)
	{
		const FIntPoint Way = FIntPoint(Entry.Key->NodePosX, Entry.Key->NodePosY) - Entry.Value;
		TestTrue(FString::Printf(TEXT("%s stays near its place, moved %d %d"), *Entry.Key->GetName(), Way.X, Way.Y), Way.X >= 0 && Way.X < 1000 && FMath::Abs(Way.Y) < 100);
	}
	TestTrue(TEXT("The late one is after the middle"), Print(TEXT("late"))->NodePosX > Print(TEXT("p12"))->NodePosX && Print(TEXT("early"))->NodePosX < Print(TEXT("p3"))->NodePosX);

	// An event of its own moves nothing
	const TMap<UEdGraphNode*, FIntPoint> Old = Places();
	if (!ApplyOk(TEXT("event Third:\n    PrintString(\"third\")")))
	{
		return false;
	}
	for (const TPair<UEdGraphNode*, FIntPoint>& Entry : Old)
	{
		TestEqual(Entry.Key->GetName() + TEXT(" is where it was"), FIntPoint(Entry.Key->NodePosX, Entry.Key->NodePosY), Entry.Value);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionLayoutInsertTest, FClarionExtendedTestBase, "ClarionExtended.Layout.Insert",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionLayoutInsertTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("event Go:\n    PrintString(\"first\")\n    SetActorHiddenInGame(true)\n    PrintText(GetObjectName(self))")))
	{
		return false;
	}
	const auto Find = [this](const TCHAR* Title)
	{
		const TObjectPtr<UEdGraphNode>* Found = EventGraph()->Nodes.FindByPredicate([Title](const UEdGraphNode* Node) { return Node->GetNodeTitle(ENodeTitleType::ListView).ToString().StartsWith(Title); });
		return Found ? Found->Get() : nullptr;
	};
	UEdGraphNode* First = Find(TEXT("Print String"));
	UEdGraphNode* Reader = Find(TEXT("Print Text"));
	UEdGraphNode* Feeder = Find(TEXT("Get Object Name"));
	UEdGraphNode* Hidden = Find(TEXT("Set Actor Hidden"));
	if (!TestTrue(TEXT("Nodes"), First && Reader && Feeder && Hidden))
	{
		return false;
	}
	// The user has the inputs under their node
	Feeder->NodePosX = Reader->NodePosX - 40;
	Feeder->NodePosY = Reader->NodePosY + 260;
	for (const UEdGraphPin* Pin : Feeder->Pins)
	{
		if (Pin->Direction == EGPD_Input && !Pin->LinkedTo.IsEmpty())
		{
			Pin->LinkedTo[0]->GetOwningNode()->NodePosX = Feeder->NodePosX;
			Pin->LinkedTo[0]->GetOwningNode()->NodePosY = Feeder->NodePosY + 120;
		}
	}
	const auto At = [](const UEdGraphNode* Node) { return FIntPoint(Node->NodePosX, Node->NodePosY); };
	const FIntPoint FirstAt = At(First);
	const FIntPoint HiddenAt = At(Hidden);
	const FIntPoint ReaderAt = At(Reader);
	const FIntPoint Under = At(Feeder) - ReaderAt;
	if (!ApplyOk(*FString::Printf(TEXT("after %s.then:\n    PrintString(\"new\")"), *Hidden->NodeGuid.ToString(EGuidFormats::Digits).Left(8))))
	{
		return false;
	}
	TestLayout();
	TestEqual(TEXT("The start of the chain stays"), At(First), FirstAt);
	TestEqual(TEXT("The node before the new one stays"), At(Hidden), HiddenAt);
	TestEqual(TEXT("The input stays under its node"), At(Feeder) - At(Reader), Under);
	TestTrue(FString::Printf(TEXT("Room for one node, %d"), At(Reader).X - ReaderAt.X), At(Reader).X - ReaderAt.X <= 300);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionLayoutEditsTest, FClarionExtendedTestBase, "ClarionExtended.Layout.ManyEdits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionLayoutEditsTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	FString Script = TEXT("var Health real\nvar Armor real\nvar Dead bool\n");
	for (const TCHAR* Event : { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D") })
	{
		Script += FString::Printf(TEXT(
			"event Go%s(Amount: float):\n"
			"  PrintString(\"%s1\")\n"
			"  if Health > Amount:\n"
			"    PrintString(\"%s2\")\n"
			"    Health = Health - Amount\n"
			"    PrintString(\"%s3\")\n"
			"  else:\n"
			"    PrintString(\"%s4\")\n"
			"    Dead = true\n"
			"    PrintString(\"%s5\")\n"), Event, Event, Event, Event, Event, Event);
	}
	if (!MakeBlueprint() || !ApplyOk(*Script))
	{
		return false;
	}
	const auto Id = [&](const TCHAR* Text)
	{
		for (const UEdGraphNode* Node : EventGraph()->Nodes)
		{
			const UEdGraphPin* Pin = Node->FindPin(TEXT("InString"));
			if (Pin && Pin->DefaultValue == Text)
			{
				return Node->NodeGuid.ToString(EGuidFormats::DigitsLower);
			}
		}
		AddError(FString(TEXT("No print of ")) + Text);
		return FString();
	};
	// Every node of a chain still runs, what was cut off would have no wire in
	const auto Unreached = [&]
	{
		int32 Count = 0;
		for (const UEdGraphNode* Node : EventGraph()->Nodes)
		{
			const UEdGraphPin* Pin = Node->FindPin(UEdGraphSchema_K2::PN_Execute, EGPD_Input);
			Count += Pin && Pin->LinkedTo.IsEmpty() ? 1 : 0;
		}
		return Count;
	};
	int32 Total = 0;
	const auto Edit = [&](const TCHAR* What, const FString& Text)
	{
		const IClaireonTool::FToolResult Result = Apply(*Text);
		TestFalse(FString::Printf(TEXT("%s: %s"), What, *Result.ErrorMessage), Result.bIsError);
		TestEqual(FString::Printf(TEXT("%s: nodes cut off"), What), Unreached(), 0);
		const TArray<FString> Problems = ClaireonBlueprintHelpers::FindLayoutProblems(EventGraph());
		if (Problems.Num() > Total)
		{
			AddError(FString::Printf(TEXT("%s: %d -> %d\n    %s"), What, Total, Problems.Num(), *FString::Join(Problems, TEXT("\n    "))));
		}
		Total = Problems.Num();
	};
	Edit(TEXT("Start"), TEXT("event Last():\n  PrintString(\"L1\")\n  PrintString(\"L2\")\n"));
	Edit(TEXT("Three calls after A1"), FString::Printf(TEXT("after %s:\n  PrintString(\"A1a\")\n  Delay(2)\n  PrintString(\"A1b\")\n"), *Id(TEXT("A1"))));
	Edit(TEXT("Branch after B2"), FString::Printf(TEXT("after %s:\n  if Health > Armor * 2 + 1:\n    PrintString(\"B2a\")\n  else:\n    PrintString(\"B2b\")\n    Delay(1)\n    PrintString(\"B2c\")\n"), *Id(TEXT("B2"))));
	Edit(TEXT("Long value in A5"), FString::Printf(TEXT("%s.InString <- KismetStringLibrary.Concat_StrStr(KismetStringLibrary.Concat_StrStr(\"x\", KismetStringLibrary.Conv_DoubleToString(Health * Armor)), \"y\")\n"), *Id(TEXT("A5"))));
	Edit(TEXT("Loop after C1"), FString::Printf(TEXT("after %s:\n  while Health > 0:\n    Health = Health - Armor\n    PrintString(\"C1a\")\n  PrintString(\"C1b\")\n"), *Id(TEXT("C1"))));
	Edit(TEXT("Calls after A4"), FString::Printf(TEXT("after %s:\n  PrintString(\"A4a\")\n  PrintString(\"A4b\")\n"), *Id(TEXT("A4"))));
	Edit(TEXT("Branch after A1a"), FString::Printf(TEXT("after %s:\n  if Dead:\n    PrintString(\"A1c\")\n    return\n  PrintString(\"A1d\")\n"), *Id(TEXT("A1a"))));
	Edit(TEXT("Calls after L1"), FString::Printf(TEXT("after %s:\n  Armor = Armor + Health\n  PrintString(\"L1a\")\n"), *Id(TEXT("L1"))));
	Edit(TEXT("Branch after D3"), FString::Printf(TEXT("after %s:\n  if Dead:\n    PrintString(\"D3a\")\n  else:\n    PrintString(\"D3b\")\n"), *Id(TEXT("D3"))));
	Edit(TEXT("Long value in B1"), FString::Printf(TEXT("%s.InString <- KismetStringLibrary.Concat_StrStr(KismetStringLibrary.Conv_DoubleToString(Health), KismetStringLibrary.Conv_DoubleToString(Armor))\n"), *Id(TEXT("B1"))));
	Edit(TEXT("Calls after C4"), FString::Printf(TEXT("after %s:\n  PrintString(\"C4a\")\n  Delay(3)\n  PrintString(\"C4b\")\n"), *Id(TEXT("C4"))));
	Edit(TEXT("Calls after B2b"), FString::Printf(TEXT("after %s:\n  Armor = Armor * 2 - Health\n  PrintString(\"B2d\")\n"), *Id(TEXT("B2b"))));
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
	const UK2Node_CallFunction* Print = FindCall(TEXT("PrintString"));
	if (!TestNotNull(TEXT("Print node"), Print))
	{
		return false;
	}
	Print->FindPinChecked(TEXT("InString"))->DefaultValue = TEXT("By hand");
	const IClaireonTool::FToolResult Stale = Edit(TEXT("d = Delay"), Old);
	TestTrue(TEXT("An old revision is refused: ") + Stale.ErrorMessage, Stale.bIsError && Stale.ErrorMessage.StartsWith(TEXT("[stale-graph]")));
	const IClaireonTool::FToolResult Fresh = Edit(TEXT("d = Delay"), ClaireonBlueprintHelpers::GraphRevision(EventGraph()));
	TestFalse(TEXT("The current one is accepted: ") + Fresh.ErrorMessage, Fresh.bIsError);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionDefaultsTest, FClarionExtendedTestBase, "ClarionExtended.Script.Defaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionDefaultsTest::RunTest(const FString& Parameters)
{
	const FString ChildPath = TEXT("/Game/__MCPTests/Auto/BP_DefaultsChild");
	const auto CleanupChild = [&]
	{
		const TGuardValue<FString> Path(AssetPath, ChildPath);
		Cleanup();
	};
	CleanupChild();
	ON_SCOPE_EXIT { CleanupChild(); Cleanup(); };
	if (!MakeBlueprint())
	{
		return false;
	}
	const TSharedRef<FJsonObject> ComponentArgs = MakeShared<FJsonObject>();
	ComponentArgs->SetStringField(TEXT("asset_path"), AssetPath);
	ComponentArgs->SetStringField(TEXT("component_class"), TEXT("StaticMeshComponent"));
	ComponentArgs->SetStringField(TEXT("component_name"), TEXT("Mesh"));
	const IClaireonTool::FToolResult Added = Call(TEXT("bp_add_component"), ComponentArgs);
	TestFalse(TEXT("bp_add_component: ") + Added.ErrorMessage, Added.bIsError);
	if (!ApplyOk(TEXT("default Tags += First\ndefault Tags[1] = Second\ndefault Tags += \"Third\"\ndefault Mesh.BodyInstance.MassScale = 2\ndefault Mesh.ComponentTags += Own")))
	{
		return false;
	}
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	const TArray<FName> Tags = Blueprint->GeneratedClass->GetDefaultObject<AActor>()->Tags;
	TestTrue(TEXT("Elements are added to an array"), Tags == TArray<FName>({ TEXT("First"), TEXT("Second"), TEXT("Third") }));
	const UStaticMeshComponent* Template = Cast<UStaticMeshComponent>(Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Mesh"))->ComponentTemplate);
	TestEqual(TEXT("Member of a struct of a component"), Template->BodyInstance.MassScale, 2.f);

	UBlueprint* Child = FKismetEditorUtilities::CreateBlueprint(Blueprint->GeneratedClass, CreatePackage(*ChildPath), TEXT("BP_DefaultsChild"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
	bool bSet = false;
	{
		const TGuardValue<FString> Path(AssetPath, ChildPath);
		bSet = ApplyOk(TEXT("default Mesh.CastShadow = false\ndefault Mesh.ComponentTags += Child"));
	}
	const UInheritableComponentHandler* Handler = Child->GetInheritableComponentHandler(/*bCreateIfNecessary=*/false);
	const UStaticMeshComponent* Override = Handler ? Cast<UStaticMeshComponent>(Handler->GetOverridenComponentTemplate(FComponentKey(Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Mesh"))))) : nullptr;
	if (bSet && TestNotNull(TEXT("The child has its own values of an inherited component"), Override))
	{
		TestTrue(TEXT("Values of the child"), !Override->CastShadow && Override->ComponentTags.Num() == 2);
		TestTrue(TEXT("The parent keeps its values"), Template->CastShadow && Template->ComponentTags.Num() == 1);
	}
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
	const TGuardValue<bool> Placeholders(GetMutableDefault<UBlueprintEditorSettings>()->bSpawnDefaultBlueprintNodes, false);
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

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionPlaceholdersTest, FClarionExtendedTestBase, "ClarionExtended.Script.Placeholders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionPlaceholdersTest::RunTest(const FString& Parameters)
{
	// A new Blueprint has grey event nodes when the editor settings are the default ones
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint(/*bPlaceholders=*/true))
	{
		return false;
	}
	TestEqual(TEXT("Grey nodes at the start"), EventGraph()->Nodes.Num(), 3);
	if (!ApplyOk(TEXT("e = event ReceiveBeginPlay\np = PrintString\ne -> p")) || !ApplyOk(TEXT("event ReceiveTick(DeltaSeconds: float):\n  PrintString(\"Tick\")")))
	{
		return false;
	}
	for (const TCHAR* Title : { TEXT("BeginPlay"), TEXT("Tick") })
	{
		const UK2Node_Event* Event = FindNode<UK2Node_Event>(Title);
		if (TestNotNull(Title, Event))
		{
			TestTrue(TEXT("The event is enabled"), Event->IsNodeEnabled() && !Event->IsAutomaticallyPlacedGhostNode());
			TestEqual(TEXT("The event runs something"), Event->FindPin(UEdGraphSchema_K2::PN_Then)->LinkedTo.Num(), 1);
		}
	}
	TestEqual(TEXT("Events and their calls, one grey node is left"), EventGraph()->Nodes.Num(), 5);
	TestLayout();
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

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionEventNodesTest, FClarionExtendedTestBase, "ClarionExtended.Script.EventNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionEventNodesTest::RunTest(const FString& Parameters)
{
	if (!MakeBlueprint())
	{
		return false;
	}
	ON_SCOPE_EXIT { Cleanup(); };
	const TSharedRef<FJsonObject> Component = MakeShared<FJsonObject>();
	Component->SetStringField(TEXT("asset_path"), AssetPath);
	Component->SetStringField(TEXT("component_class"), TEXT("BoxComponent"));
	Component->SetStringField(TEXT("component_name"), TEXT("Box"));
	TestFalse(TEXT("A component"), Call(TEXT("bp_add_component"), Component).bIsError);
	const auto Run = [this](const TCHAR* What, const TCHAR* Script)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("compile"), true);
		const IClaireonTool::FToolResult Result = Call(TEXT("bp_apply_delta"), Args);
		TestFalse(FString::Printf(TEXT("%s: %s"), What, *Result.ErrorMessage), Result.bIsError);
		TestTrue(FString::Printf(TEXT("%s compiles: %s"), What, *Result.Summary), Blueprint->Status != BS_Error);
	};
	const auto Count = [this](const TCHAR* Class)
	{
		return (int32)Algo::CountIf(EventGraph()->Nodes, [Class](const UEdGraphNode* Node) { return Node->GetClass()->GetName() == Class; });
	};
	Run(TEXT("Event of a component"), TEXT("over = event Box.OnComponentBeginOverlap\np = KismetSystemLibrary.PrintString\nover -> p"));
	Run(TEXT("Block of a component event"), TEXT("event Box.OnComponentEndOverlap(OtherActor):\n    PrintString(GetObjectName(OtherActor))"));
	Run(TEXT("Block of an event that is there"), TEXT("after \"On Component End Overlap (Box)\".then:\n    PrintString(\"more\")"));
	TestEqual(TEXT("Component events"), Count(TEXT("K2Node_ComponentBoundEvent")), 2);
	Run(TEXT("Timeline"), TEXT("t = Timeline timeline_name=Fade length=2 loop=true\ne = event ReceiveBeginPlay\ne -> t.Play"));
	const UTimelineTemplate* Timeline = Blueprint->FindTimelineTemplateByVariableName(TEXT("Fade"));
	TestTrue(TEXT("Timeline settings"), Timeline && Timeline->bLoop && FMath::IsNearlyEqual(Timeline->TimelineLength, 2.f));
	Run(TEXT("Bind an event"), TEXT("h = event HandleHit in=Other:Actor\nb = AddDelegate delegate_name=OnDestroyed\nd = AssignDelegate delegate_name=OnActorBeginOverlap\nb -> d"));
	TestEqual(TEXT("Bind node"), Count(TEXT("K2Node_AddDelegate")), 1);
	TestEqual(TEXT("Assign node with its event"), Count(TEXT("K2Node_AssignDelegate")), 1);
	Run(TEXT("Add Component node"), TEXT("a = AddComponent component_class=PointLightComponent"));
	TestEqual(TEXT("Component template"), Blueprint->ComponentTemplates.Num(), 1);

	const TSharedRef<FJsonObject> Twice = MakeShared<FJsonObject>();
	Twice->SetStringField(TEXT("asset_path"), AssetPath);
	Twice->SetStringField(TEXT("script"), TEXT("x = event Box.OnComponentBeginOverlap"));
	TestTrue(TEXT("A second event of the same kind is refused"), Call(TEXT("bp_apply_delta"), Twice).bIsError);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionReadInPIETest, FClarionExtendedTestBase, "ClarionExtended.Read.WhilePlaying",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionReadInPIETest::RunTest(const FString& Parameters)
{
	FClaireonServer* Server = FModuleManager::GetModuleChecked<FClaireonModule>(TEXT("Claireon")).GetServer();
	for (const TCHAR* Name : { TEXT("python_execute"), TEXT("bp_get_graph"), TEXT("bp_inspect_node"), TEXT("bp_list_graphs"), TEXT("bp_search"),
		TEXT("bp_get_properties"), TEXT("bp_get_component_details"), TEXT("behaviortree_get_text"), TEXT("level_sequence_get_text"), TEXT("uobject_inspect"), TEXT("log_tail") })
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
	const FString Lines = Run(TEXT("import sys\nprint('a', end='')\nprint('b')\nprint('c\\nd')\nsys.stdout.write('tail')")).Logs.Replace(TEXT("\r\n"), TEXT("\n"));
	TestTrue(TEXT("Printed lines come without gaps: ") + Lines, Lines.Contains(TEXT("ab\nc\nd\ntail")));
	const double Start = FPlatformTime::Seconds();
	Run(TEXT("for i in range(40): print()"));
	TestTrue(TEXT("Printing does not wait for the disk"), FPlatformTime::Seconds() - Start < 0.25);
	Run(TEXT("del clarion_values, clarion_twice"));

	const FString Printed = Run(TEXT("r = claireon.Result({'summary': 'Two rows', 'warnings': ['Old'], 'data': {'text': 'A = 1\\n', 'empty': [], 'names': ['x', 'y z'], 'rows': [{'id': 1, 'on': True}, {'id': 2, 'size': 0.5}]}})\nprint(r)\nprint(r['data']['rows'][1]['size'], r.text)")).Logs.Replace(TEXT("\r\n"), TEXT("\n"));
	TestTrue(TEXT("A result prints as text and stays a dict: ") + Printed, Printed.Contains(TEXT("Two rows\nwarning: Old\nA = 1\nnames: x, \"y z\"\nrows:\n  - id=1 on=true\n  - id=2 size=0.5\n0.5 A = 1")));
	const FString Table = Run(TEXT("print(claireon.Data({'rows': [{'id': i, 'name': 'n %d' % i, 'none': ''} for i in range(3)]}))")).Logs.Replace(TEXT("\r\n"), TEXT("\n"));
	TestTrue(TEXT("Many rows are a table: ") + Table, Table.Contains(TEXT("rows:\n  id | name\n  0 | n 0\n  1 | n 1\n  2 | n 2")));
	const FString Failed = Run(TEXT("try:\n    claireon.bp_get_graph(asset_path='/Game/NoSuchAsset')\nexcept RuntimeError as e:\n    print('[' + str(e).splitlines()[0] + ']', type(e.args[1]).__name__)")).Logs;
	TestTrue(TEXT("An error is one plain line first: ") + Failed, Failed.Contains(TEXT("[Tool 'bp_get_graph' failed: ")) && Failed.Contains(TEXT("] dict")));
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
		return Call(TEXT("tool_search"), Args).Data->GetStringField(TEXT("text"));
	};
	const FString Read = Help(TEXT("bp_get_graph"));
	TestTrue(FString::Printf(TEXT("bp_get_graph help is short: %d"), Read.Len()), Read.Len() < 6000 && Read.Contains(TEXT("- event:")));
	const FString Edit = Help(TEXT("bp_apply_delta"));
	TestTrue(TEXT("The script syntax is there in full, the arrays are not"), Edit.Contains(TEXT("asset /Game/A")) && !Edit.Contains(TEXT("pin_defaults")));
	const FString Material = Help(TEXT("material_apply_delta"));
	TestTrue(TEXT("The short signature: ") + Material, Material.StartsWith(TEXT("material_apply_delta(asset_path, script, compile: bool=None, save: bool=None, dry_run: bool=None)\n")));
	const TSharedRef<FJsonObject> Search = MakeShared<FJsonObject>();
	Search->SetStringField(TEXT("query"), TEXT("material"));
	const FString List = Call(TEXT("tool_search"), Search).Data->GetStringField(TEXT("text"));
	TestTrue(FString::Printf(TEXT("A search is a short list: %d"), List.Len()), List.Len() < 3500 && List.Contains(TEXT("material_get_text(asset_path, all: bool=None)\n    Read a material")));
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

	const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("asset_path"), AssetPath);
	Args->SetStringField(TEXT("script"), TEXT("Root\n  BTComposite_Selector as main\n    @BTService_DefaultFocus\n    @BTDecorator_Blackboard\n"));
	const IClaireonTool::FToolResult Result = Call(TEXT("behaviortree_apply_delta"), Args);
	TestFalse(TEXT("behaviortree_apply_delta: ") + Result.ErrorMessage, Result.bIsError);
	if (TestEqual(TEXT("No loose copies in the graph"), Graph->Nodes.Num(), 2))
	{
		TestEqual(TEXT("Sub nodes of the selector"), CastChecked<UAIGraphNode>(Graph->Nodes[1])->SubNodes.Num(), 2);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionBehaviorTreeScriptTest, FClarionExtendedTestBase, "ClarionExtended.BehaviorTree.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionBehaviorTreeScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/BT_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	// Never opened in the editor, so it has no graph yet
	UBehaviorTree* Tree = Cast<UBehaviorTree>(FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("BT_Script"), TEXT("/Game/__MCPTests/Auto"), UBehaviorTree::StaticClass(), nullptr));
	if (!TestNotNull(TEXT("Behavior Tree"), Tree))
	{
		return false;
	}
	const auto Run = [&](const FString& Script)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		return Call(TEXT("behaviortree_apply_delta"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("behaviortree_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	const auto Overlaps = [&]
	{
		TArray<FBox2D> Boxes;
		for (const UEdGraphNode* Node : Tree->BTGraph->Nodes)
		{
			Boxes.Add(FClaireonBehaviorTreeLayout::Box(CastChecked<UBehaviorTreeGraphNode>(Node)));
		}
		int32 Count = 0;
		for (int32 A = 0; A < Boxes.Num(); ++A)
		{
			for (int32 B = A + 1; B < Boxes.Num(); ++B)
			{
				Count += Boxes[A].Intersect(Boxes[B]) ? 1 : 0;
			}
		}
		return Count;
	};

	const IClaireonTool::FToolResult Made = Run(TEXT(
		"Root\n"
		"  BlackboardAsset = None\n"
		"  BTComposite_Selector as main\n"
		"    @BTService_DefaultFocus\n"
		"    BTComposite_Sequence as left\n"
		"      BTTask_Wait\n"
		"        WaitTime = 7\n"
		"        NodeName = \"Rest # a bit\"\n"
		"      BTTask_Wait   # default time\n"
		"    BTComposite_SimpleParallel\n"
		"      BTTask_Wait\n"
		"      BTComposite_Sequence\n"
		"        BTTask_Wait\n"));
	if (!TestFalse(TEXT("Make a tree: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	const FString Text = Read();
	TestTrue(TEXT("Value in the text: ") + Text, Text.Contains(TEXT("WaitTime = 7\n")));
	TestTrue(TEXT("Name in the text"), Text.Contains(TEXT("NodeName = \"Rest # a bit\"")));
	TestTrue(TEXT("Service in the text"), Text.Contains(TEXT("    @BTService_DefaultFocus #")));
	TestEqual(TEXT("Nodes in the graph, services are not there"), Tree->BTGraph->Nodes.Num(), 9);
	TestEqual(TEXT("Overlaps of a new tree"), Overlaps(), 0);
	TestTrue(TEXT("Runtime tree"), Tree->RootNode && Tree->RootNode->Children.Num() == 2 && Tree->RootNode->Services.Num() == 1);

	// A node owned by the graph is missing in a cooked build
	const auto OwnedByGraph = [&]
	{
		TArray<UObject*> Inner;
		GetObjectsWithOuter(Tree->BTGraph, Inner, true);
		return Inner.FilterByPredicate([](const UObject* Object) { return Object->IsA<UBTNode>(); }).Num();
	};
	TestEqual(TEXT("Runtime nodes owned by the graph"), OwnedByGraph(), 0);
	if (Tree->RootNode)
	{
		TestTrue(TEXT("Owner of the runtime root"), Tree->RootNode->GetOuter() == Tree);

		// As earlier versions saved it
		Tree->RootNode->Rename(nullptr, Tree->BTGraph->Nodes[0], REN_DontCreateRedirectors);
		TestEqual(TEXT("Runtime nodes owned by the graph in an old tree"), OwnedByGraph(), 1);
		const IClaireonTool::FToolResult Repaired = Run(TEXT("Root\n"));
		TestFalse(TEXT("Repair an old tree: ") + Repaired.ErrorMessage, Repaired.bIsError);
		TestEqual(TEXT("Runtime nodes owned by the graph after the repair"), OwnedByGraph(), 0);
	}

	// The text that was read is a script that changes nothing
	const IClaireonTool::FToolResult Again = Run(Text);
	TestFalse(TEXT("Run the same text: ") + Again.ErrorMessage, Again.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);

	const UBehaviorTreeGraphNode* Selector = FClaireonBehaviorTreeLayout::Children(CastChecked<UBehaviorTreeGraphNode>(Tree->BTGraph->Nodes[0]))[0];
	const auto Id = [](const UEdGraphNode* Node) { return TEXT("#") + Node->NodeGuid.ToString(EGuidFormats::DigitsLower); };
	const UBehaviorTreeGraphNode* Sequence = FClaireonBehaviorTreeLayout::Children(Selector)[0];
	const UBehaviorTreeGraphNode* Parallel = FClaireonBehaviorTreeLayout::Children(Selector)[1];

	// A mistake at the end leaves the tree as it was
	const IClaireonTool::FToolResult Wrong = Run(Id(Sequence) + TEXT("\n  BTTask_Wait\n    WaitTim = 3\n"));
	TestTrue(TEXT("Code and line of an error: ") + Wrong.ErrorMessage, Wrong.bIsError && Wrong.ErrorMessage.StartsWith(TEXT("[bad-default] script line 3")));
	const IClaireonTool::FToolResult Second = Run(TEXT("Root\n  BTComposite_Selector\n"));
	TestTrue(TEXT("Second child of the root: ") + Second.ErrorMessage, Second.bIsError && Second.ErrorMessage.Contains(TEXT("[bad-link]")));
	TestEqual(TEXT("Text after mistakes"), Read(), Text);

	const IClaireonTool::FToolResult Edited = Run(
		Id(Selector) + TEXT("\n  BTTask_MakeNoise as first at 0\n    @BTDecorator_Cooldown\n      CoolDownTime = 2.5\n") +
		Id(Sequence) + TEXT("\n  ") + Id(Parallel) + TEXT(" at 0\n"));
	TestFalse(TEXT("Insert and move: ") + Edited.ErrorMessage, Edited.bIsError);
	const TArray<UBehaviorTreeGraphNode*> Row = FClaireonBehaviorTreeLayout::Children(Selector);
	if (!TestTrue(TEXT("Order after the insert: ") + Read(), Row.Num() == 2 && Row[1] == Sequence && Row[0]->NodePosX < Row[1]->NodePosX && Row[0]->Decorators.Num() == 1))
	{
		return false;
	}
	TestTrue(TEXT("Moved node is first"), FClaireonBehaviorTreeLayout::Children(Sequence)[0] == Parallel);
	TestEqual(TEXT("Overlaps after edits: ") + Read(), Overlaps(), 0);

	// A loose copy, as earlier versions left them
	Tree->BTGraph->Nodes.Add(Row[0]->Decorators[0]);
	const IClaireonTool::FToolResult Removed = Run(TEXT("del ") + Id(Sequence));
	TestFalse(TEXT("Remove: ") + Removed.ErrorMessage, Removed.bIsError);
	TestEqual(TEXT("Nodes after the removal"), Tree->BTGraph->Nodes.Num(), 3);
	TestEqual(TEXT("Decorator stays in its node"), Row[0]->Decorators.Num(), 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionAssetScriptTest, FClarionExtendedTestBase, "ClarionExtended.Tools.AssetScript",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionAssetScriptTest::RunTest(const FString& Parameters)
{
	UClass* Class = LoadObject<UClass>(nullptr, TEXT("/Script/EnhancedInput.InputAction"));
	if (!Class)
	{
		AddInfo(TEXT("Enhanced Input is off, nothing to test"));
		return true;
	}
	AssetPath = TEXT("/Game/__MCPTests/Auto/IA_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	UObject* Asset = NewObject<UDataAsset>(CreatePackage(*AssetPath), Class, TEXT("IA_Script"), RF_Public | RF_Standalone | RF_Transactional);
	const auto Run = [&](const TCHAR* Script)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("script"), Script);
		return Call(TEXT("uobject_apply_script"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("uobject_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};

	const IClaireonTool::FToolResult Set = Run(TEXT(
		"asset /Game/__MCPTests/Auto/IA_Script\n"
		"ValueType = Axis2D   # a comment\n"
		"bConsumeInput = false\n"
		"Triggers += InputTriggerHold\n"
		"Triggers[0].HoldTimeThreshold = 2.5\n"
		"Triggers[1] = InputTriggerPressed\n"));
	TestFalse(TEXT("Script: ") + Set.ErrorMessage, Set.bIsError);
	const FString Text = Read();
	TestTrue(TEXT("Values in the text: ") + Text, Text.Contains(TEXT("ValueType = Axis2D\n")) && Text.Contains(TEXT("bConsumeInput = False\n")));
	TestTrue(TEXT("Object inside the asset"), Text.Contains(TEXT("Triggers[0].HoldTimeThreshold = 2.5")) && Text.Contains(TEXT("Triggers[1] = InputTriggerPressed")));

	const IClaireonTool::FToolResult Wrong = Run(TEXT("asset /Game/__MCPTests/Auto/IA_Script\nbConsumeInput = true\nNoSuchThing = 1\n"));
	TestTrue(TEXT("Error: ") + Wrong.ErrorMessage, Wrong.bIsError && Wrong.ErrorMessage.StartsWith(TEXT("[bad-default] script line 3")));
	TestEqual(TEXT("Text after a mistake"), Read(), Text);

	TestFalse(TEXT("Object inside again"), Run(TEXT("asset /Game/__MCPTests/Auto/IA_Script\nTriggers[0].HoldTimeThreshold = 9\n")).bIsError);
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo of an object inside"), Read(), Text);

	// The text rebuilds the asset from nothing
	const IClaireonTool::FToolResult Emptied = Run(TEXT("asset /Game/__MCPTests/Auto/IA_Script\ndel Triggers[1]\ndel Triggers[0]\nValueType = Boolean\nbConsumeInput = true\n"));
	TestFalse(TEXT("Back to defaults: ") + Emptied.ErrorMessage, Emptied.bIsError);
	TestEqual(TEXT("Text of a default asset"), Read(), FString());
	const IClaireonTool::FToolResult Rebuilt = Run(*(TEXT("asset /Game/__MCPTests/Auto/IA_Script\n") + Text));
	TestFalse(TEXT("Rebuild: ") + Rebuilt.ErrorMessage, Rebuilt.bIsError);
	TestEqual(TEXT("Rebuilt text"), Read(), Text);
	return TestNotNull(TEXT("Asset"), Asset);
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionNestedScriptTest, FClarionExtendedTestBase, "ClarionExtended.Tools.NestedScript",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionNestedScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("uobject_apply_script");
	const TCHAR* Get = TEXT("uobject_get_text");

	// Keys of a blackboard hold objects of their own, the engine makes the first one
	const UBlackboardData* Blackboard = MakeAsset<UBlackboardData>(TEXT("/Game/__MCPTests/Auto/BB_Nested"));
	const FString Empty = ReadScript(Get);
	const IClaireonTool::FToolResult Keys = RunScript(Apply, TEXT(
		"Keys[1].EntryName = Target\n"
		"Keys[1].KeyType = BlackboardKeyType_Object\n"
		"Keys[1].KeyType.BaseClass = /Script/Engine.Actor\n"
		"Keys[2].EntryName = Range\n"
		"Keys[2].KeyType = BlackboardKeyType_Float\n"));
	TestFalse(TEXT("Keys: ") + Keys.ErrorMessage, Keys.bIsError);
	const UBlackboardKeyType_Object* Target = Blackboard->Keys.Num() == 3 ? Cast<UBlackboardKeyType_Object>(Blackboard->Keys[1].KeyType) : nullptr;
	TestTrue(TEXT("Class of the key"), Target && Target->BaseClass == AActor::StaticClass());
	TestTrue(TEXT("Each key has its object"), Target && Blackboard->Keys[2].KeyType && Blackboard->Keys[2].KeyType != Target);
	TestTrue(TEXT("Ids of the keys"), Blackboard->GetKeyID(TEXT("Range")) != FBlackboard::InvalidKey);
	const FString Text = ReadScript(Get);
	const IClaireonTool::FToolResult Twice = RunScript(Apply, TEXT("Keys[3].EntryName = Range\nKeys[3].KeyType = BlackboardKeyType_Bool\n"));
	TestTrue(TEXT("The same key twice: ") + Twice.ErrorMessage, Twice.bIsError && Twice.ErrorMessage.Contains(TEXT("twice")));
	TestEqual(TEXT("Text after a mistake"), ReadScript(Get), Text);
	TestFalse(TEXT("Remove keys"), RunScript(Apply, TEXT("del Keys[2]\ndel Keys[1]\n")).bIsError);
	TestEqual(TEXT("Empty again"), ReadScript(Get), Empty);
	TestFalse(TEXT("Paste"), RunScript(Apply, Text).bIsError);
	TestEqual(TEXT("Pasted keys"), ReadScript(Get), Text);
	Cleanup();

	// Sound Classes keep each other as parent and child, a check must not touch them
	USoundClass* Child = MakeAsset<USoundClass>(TEXT("/Game/__MCPTests/Auto/SC_Child"));
	const USoundClass* Parent = MakeAsset<USoundClass>(TEXT("/Game/__MCPTests/Auto/SC_Parent"));
	const FString Line = TEXT("ChildClasses += /Game/__MCPTests/Auto/SC_Child.SC_Child\n");
	TestFalse(TEXT("Check of a child"), RunScript(Apply, Line, true).bIsError);
	TestNull(TEXT("A check gives no parent"), Child->ParentClass.Get());
	TestFalse(TEXT("Add a child"), RunScript(Apply, Line).bIsError);
	TestTrue(TEXT("Parent of the child"), Child->ParentClass == Parent);
	TestFalse(TEXT("Remove the child"), RunScript(Apply, TEXT("del ChildClasses[0]\n")).bIsError);
	TestNull(TEXT("No parent again"), Child->ParentClass.Get());
	Cleanup();
	AssetPath = TEXT("/Game/__MCPTests/Auto/SC_Child");
	Cleanup();

	// Values of a map by their key, a key can have dots
	UClass* Class = LoadObject<UClass>(nullptr, TEXT("/Script/EnhancedInput.InputMappingContext"));
	if (!Class)
	{
		AddInfo(TEXT("Enhanced Input is off, maps were not tested"));
		return true;
	}
	AssetPath = TEXT("/Game/__MCPTests/Auto/IMC_Nested");
	Cleanup();
	NewObject<UDataAsset>(CreatePackage(*AssetPath), Class, TEXT("IMC_Nested"), RF_Public | RF_Standalone | RF_Transactional);
	const IClaireonTool::FToolResult Mapped = RunScript(Apply, TEXT(
		"DefaultKeyMappings.Mappings[0].Key = W\n"
		"DefaultKeyMappings.Mappings[0].Modifiers[0] = InputModifierNegate\n"
		"DefaultKeyMappings.Mappings[0].Modifiers[0].bX = false\n"
		"MappingProfileOverrides[\"Profile.Left.Hand\"].Mappings[0].Key = Gamepad_Left2D\n"
		"MappingProfileOverrides[\"Profile.Left.Hand\"].Mappings[0].Triggers[0] = InputTriggerHold\n"));
	TestFalse(TEXT("Mappings: ") + Mapped.ErrorMessage, Mapped.bIsError);
	const FString Mappings = ReadScript(Get);
	TestTrue(TEXT("Modifier: ") + Mappings, Mappings.Contains(TEXT("DefaultKeyMappings.Mappings[0].Modifiers[0].bX = False\n")));
	TestTrue(TEXT("Map value: ") + Mappings, Mappings.Contains(TEXT("MappingProfileOverrides[\"Profile.Left.Hand\"].Mappings[0].Key = Gamepad_Left2D\n")));
	TestFalse(TEXT("Remove a map key"), RunScript(Apply, TEXT("del MappingProfileOverrides[\"Profile.Left.Hand\"]\ndel DefaultKeyMappings.Mappings[0]\n")).bIsError);
	TestEqual(TEXT("Nothing is mapped"), ReadScript(Get), FString());
	TestFalse(TEXT("Paste mappings"), RunScript(Apply, Mappings).bIsError);
	TestEqual(TEXT("Pasted mappings"), ReadScript(Get), Mappings);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionEQSScriptTest, FClarionExtendedTestBase, "ClarionExtended.EQS.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionEQSScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("eqs_apply_delta");
	const TCHAR* Get = TEXT("eqs_get_text");
	UEnvQuery* Query = MakeAsset<UEnvQuery>(TEXT("/Game/__MCPTests/Auto/EQS_Script"));
	const IClaireonTool::FToolResult Made = RunScript(Apply, TEXT(
		"SimpleGrid as Grid\n"
		"  GridSize = 700\n"
		"  SpaceBetween.DataBinding = AIDataProvider_QueryParams\n"
		"  SpaceBetween.DataBinding.ParamName = Gap\n"
		"  Distance as Far\n"
		"    FloatValueMax = 400\n"
		"  Trace as Sight\n"
		"    Enabled = false\n"
		"OnCircle as Circle at 0\n"
		"  CircleRadius = 300\n"));
	TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError);
	const FString Text = ReadScript(Get);
	const auto IdOf = [&](const TCHAR* Class)
	{
		FRegexMatcher Matcher(FRegexPattern(FString(Class) + TEXT(" #(\\w+)")), ReadScript(Get));
		return Matcher.FindNext() ? Matcher.GetCaptureGroup(1) : FString();
	};
	TestTrue(TEXT("Circle goes first: ") + Text, Text.StartsWith(TEXT("EnvQueryGenerator_OnCircle")));
	TestTrue(TEXT("Values: ") + Text, Text.Contains(TEXT("  GridSize = 700\n")) && Text.Contains(TEXT("  SpaceBetween.DataBinding.ParamName = Gap\n")) && Text.Contains(TEXT("    Enabled = False\n")));
	const TArray<UEnvQueryOption*>& Options = Query->GetOptions();
	if (!TestEqual(TEXT("Options of the query"), Options.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("A test that is off does not run"), Options[1]->Tests.Num(), 1);

	const IClaireonTool::FToolResult Wrong = RunScript(Apply, FString::Printf(TEXT("#%s\n  CircleRadius = 5\n  NoSuchThing = 1\n"), *IdOf(TEXT("OnCircle"))));
	TestTrue(TEXT("Error: ") + Wrong.ErrorMessage, Wrong.bIsError && Wrong.ErrorMessage.Contains(TEXT("script line 3")));
	TestTrue(TEXT("Unknown id"), RunScript(Apply, TEXT("#abcdef\n")).ErrorMessage.Contains(TEXT("[unknown-node]")));
	TestEqual(TEXT("Text after a mistake"), ReadScript(Get), Text);

	const IClaireonTool::FToolResult Edited = RunScript(Apply, FString::Printf(TEXT("#%s\n  Generator = Donut\n#%s\n  SpaceBetween = 50\n  #%s at 0\n    Enabled = true\ndel #%s\n"),
		*IdOf(TEXT("OnCircle")), *IdOf(TEXT("SimpleGrid")), *IdOf(TEXT("Trace")), *IdOf(TEXT("Distance"))));
	TestFalse(TEXT("Edit: ") + Edited.ErrorMessage, Edited.bIsError);
	const FString After = ReadScript(Get);
	TestTrue(TEXT("Generator: ") + After, After.StartsWith(TEXT("EnvQueryGenerator_Donut")) && !After.Contains(TEXT("Distance")));
	TestTrue(TEXT("No binding: ") + After, After.Contains(TEXT("  SpaceBetween = 50\n")) && !After.Contains(TEXT("DataBinding")));
	TestTrue(TEXT("The other test runs"), Query->GetOptions().Num() == 2 && Query->GetOptions()[1]->Tests.Num() == 1 && Query->GetOptions()[1]->Tests[0]->GetClass()->GetName() == TEXT("EnvQueryTest_Trace"));

	Cleanup();
	MakeAsset<UEnvQuery>(TEXT("/Game/__MCPTests/Auto/EQS_Script"));
	TestFalse(TEXT("Paste"), RunScript(Apply, Text).bIsError);
	TestEqual(TEXT("Pasted query"), WithoutIds(ReadScript(Get)), WithoutIds(Text));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionSoundCueScriptTest, FClarionExtendedTestBase, "ClarionExtended.SoundCue.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionSoundCueScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("soundcue_apply_delta");
	const TCHAR* Get = TEXT("soundcue_get_text");
	const USoundCue* Cue = MakeAsset<USoundCue>(TEXT("/Game/__MCPTests/Auto/Cue_Script"));
	const IClaireonTool::FToolResult Made = RunScript(Apply, TEXT(
		"VolumeMultiplier = 0.5\n"
		"Output\n"
		"  Modulator as Mod\n"
		"    PitchMin = 0.9\n"
		"    Random as Pick\n"
		"      Weights[1] = 3\n"
		"      WavePlayer as First\n"
		"        bLooping = true\n"
		"      WavePlayer as Second\n"
		"      Delay as Late\n"
		"        Input[0] <- #First\n"));
	TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError);
	const FString Text = ReadScript(Get);
	const auto IdOf = [&](const TCHAR* Class, int32 Skip = 0)
	{
		FRegexMatcher Matcher(FRegexPattern(FString(Class) + TEXT(" #(\\w+)")), ReadScript(Get));
		bool bFound = Matcher.FindNext();
		for (; bFound && Skip > 0; --Skip)
		{
			bFound = Matcher.FindNext();
		}
		return bFound ? Matcher.GetCaptureGroup(1) : FString();
	};
	const USoundNode* Mod = Cue->FirstNode;
	const USoundNode* Pick = Mod && Mod->ChildNodes.Num() == 1 ? Mod->ChildNodes[0].Get() : nullptr;
	if (!TestTrue(TEXT("Nodes: ") + Text, Pick && Pick->ChildNodes.Num() == 3 && Cue->AllNodes.Num() == 5))
	{
		return false;
	}
	TestTrue(TEXT("One player in two places"), Pick->ChildNodes[2]->ChildNodes.Num() == 1 && Pick->ChildNodes[2]->ChildNodes[0] == Pick->ChildNodes[0]);
	TestTrue(TEXT("Values: ") + Text, Text.StartsWith(TEXT("VolumeMultiplier = 0.5\n")) && Text.Contains(TEXT("Weights = (1.000000,3.000000,1.000000)")) && Text.Contains(TEXT("bLooping = True")));
	for (const USoundNode* Node : Cue->AllNodes)
	{
		int32 Links = 0;
		for (const UEdGraphPin* Pin : Node->GraphNode->Pins)
		{
			Links += Pin->Direction == EGPD_Input ? Pin->LinkedTo.Num() : 0;
		}
		TestEqual(Node->GetName() + TEXT(" has the wires of its inputs"), Links, Node->ChildNodes.Num());
		for (const USoundNode* Child : Node->ChildNodes)
		{
			TestTrue(Child->GetName() + TEXT(" is left of its parent"), Child->GraphNode->NodePosX < Node->GraphNode->NodePosX);
		}
	}

	TestTrue(TEXT("A loop"), RunScript(Apply, FString::Printf(TEXT("#%s\n  #%s\n"), *IdOf(TEXT("SoundNodeDelay")), *IdOf(TEXT("SoundNodeRandom")))).bIsError);
	TestTrue(TEXT("Too many inputs"), RunScript(Apply, FString::Printf(TEXT("#%s\n  WavePlayer\n"), *IdOf(TEXT("SoundNodeModulator")))).bIsError);
	TestEqual(TEXT("Text after mistakes"), ReadScript(Get), Text);

	const IClaireonTool::FToolResult Edited = RunScript(Apply, FString::Printf(TEXT("Output\n  #%s\n    #%s at 0\ndel #%s\ndel #%s\n"),
		*IdOf(TEXT("SoundNodeRandom")), *IdOf(TEXT("SoundNodeDelay")), *IdOf(TEXT("SoundNodeModulator")), *IdOf(TEXT("SoundNodeWavePlayer"), 1)));
	TestFalse(TEXT("Edit: ") + Edited.ErrorMessage, Edited.bIsError);
	TestTrue(TEXT("After the edit: ") + ReadScript(Get), Cue->FirstNode == Pick && Pick->ChildNodes.Num() == 2 && Pick->ChildNodes[0]->GetClass()->GetName() == TEXT("SoundNodeDelay") && Cue->AllNodes.Num() == 3);

	Cleanup();
	MakeAsset<USoundCue>(TEXT("/Game/__MCPTests/Auto/Cue_Script"));
	TestFalse(TEXT("Paste"), RunScript(Apply, Text).bIsError);
	TestEqual(TEXT("Pasted cue"), WithoutIds(ReadScript(Get)), WithoutIds(Text));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionTableScriptTest, FClarionExtendedTestBase, "ClarionExtended.Tools.TableScript",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionTableScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/DT_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	const auto Run = [&](const FString& Script, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(TEXT("uobject_apply_script"), Args);
	};
	const auto Read = [&](const TCHAR* Filter = TEXT(""))
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("filter"), Filter);
		const IClaireonTool::FToolResult Result = Call(TEXT("uobject_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};

	UDataTable* Table = NewObject<UDataTable>(CreatePackage(*AssetPath), TEXT("DT_Script"), RF_Public | RF_Standalone | RF_Transactional);
	Table->RowStruct = FGameplayTagTableRow::StaticStruct();
	const FString Rows = TEXT("row First\n  Tag = Test.One\n  DevComment = \"One # two\"\nrow Second\n  Tag = Test.Two\nrow Third\n");
	const IClaireonTool::FToolResult Dry = Run(Rows, /*bDryRun=*/true);
	TestFalse(TEXT("Dry run: ") + Dry.ErrorMessage, Dry.bIsError);
	TestEqual(TEXT("Rows after a dry run"), Table->GetRowMap().Num(), 0);
	const IClaireonTool::FToolResult Made = Run(Rows);
	TestFalse(TEXT("Rows: ") + Made.ErrorMessage, Made.bIsError);
	TestEqual(TEXT("Rows made"), Table->GetRowMap().Num(), 3);
	const FString Text = Read();
	TestTrue(TEXT("Text: ") + Text, Text.EndsWith(Rows));
	TestTrue(TEXT("Filter: ") + Read(TEXT("Test.Two")), Read(TEXT("Test.Two")).EndsWith(TEXT("row Second\n  Tag = Test.Two\n")) && !Read(TEXT("Test.Two")).Contains(TEXT("row First")));

	const IClaireonTool::FToolResult Wrong = Run(TEXT("row First\n  Tag = Test.Other\n  NoSuchColumn = 1\n"));
	TestTrue(TEXT("Unknown column: ") + Wrong.ErrorMessage, Wrong.bIsError && Wrong.ErrorMessage.Contains(TEXT("script line 3")) && Wrong.ErrorMessage.Contains(TEXT("DevComment: FString")));
	TestTrue(TEXT("Unknown row"), Run(TEXT("del row Nobody\n")).bIsError);
	TestTrue(TEXT("Row struct"), Run(TEXT("RowStruct = /Script/Engine.TableRowBase\n")).bIsError);
	TestEqual(TEXT("Text after mistakes"), Read(), Text);

	const IClaireonTool::FToolResult Edited = Run(TEXT("del row Third\nrow First\n  DevComment = \"New\"\n"));
	TestFalse(TEXT("Edit: ") + Edited.ErrorMessage, Edited.bIsError);
	TestTrue(TEXT("Edited: ") + Read(), Read().EndsWith(TEXT("row First\n  Tag = Test.One\n  DevComment = \"New\"\nrow Second\n  Tag = Test.Two\n")));

	// The rows keep their order when all of them are made again
	TestFalse(TEXT("Delete rows"), Run(TEXT("del row First\ndel row Second\n")).bIsError);
	TestFalse(TEXT("Rows again"), Run(Rows).bIsError);
	TestEqual(TEXT("Rebuilt text"), Read(), Text);

	Cleanup();
	AssetPath = TEXT("/Game/__MCPTests/Auto/ST_Script");
	UStringTable* Strings = NewObject<UStringTable>(CreatePackage(*AssetPath), TEXT("ST_Script"), RF_Public | RF_Standalone | RF_Transactional);
	const FString Lines = TEXT("Hello = \"Hi, \"you\"\\nthere\"\n\"a = b\" = \"Equals\"\nLast = \"\"\n");
	TestFalse(TEXT("Strings dry run"), Run(Lines, /*bDryRun=*/true).bIsError);
	TestTrue(TEXT("Strings after a dry run"), Read().StartsWith(TEXT("# 0 of 0")));
	const IClaireonTool::FToolResult Added = Run(Lines);
	TestFalse(TEXT("Strings: ") + Added.ErrorMessage, Added.bIsError);
	TestTrue(TEXT("Strings text: ") + Read(), Read().EndsWith(Lines));
	FString Source;
	TestTrue(TEXT("Source string"), Strings->GetStringTable()->GetSourceString(TEXT("Hello"), Source) && Source == TEXT("Hi, \"you\"\nthere"));
	TestTrue(TEXT("Missing quotes"), Run(TEXT("Last = text\ndel Hello\n")).bIsError);
	TestTrue(TEXT("Deleted twice"), Run(TEXT("del Last\ndel Last\n")).bIsError);
	TestTrue(TEXT("Strings after mistakes"), Read().EndsWith(Lines));
	TestFalse(TEXT("Delete strings"), Run(TEXT("del \"a = b\"\ndel Last\n")).bIsError);
	TestTrue(TEXT("Strings left: ") + Read(), Read().StartsWith(TEXT("# 1 of 1")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionWidgetScriptTest, FClarionExtendedTestBase, "ClarionExtended.Widget.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionWidgetScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/WBP_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
	Factory->ParentClass = UUserWidget::StaticClass();
	UWidgetBlueprint* Widget = Cast<UWidgetBlueprint>(FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("WBP_Script"), TEXT("/Game/__MCPTests/Auto"), UWidgetBlueprint::StaticClass(), Factory));
	if (!TestNotNull(TEXT("Widget Blueprint"), Widget))
	{
		return false;
	}
	const auto Run = [&](const FString& Script, bool bCompile = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("compile"), bCompile);
		return Call(TEXT("widgetbp_apply_delta"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("widgetbp_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};

	if (Widget->WidgetTree->RootWidget)
	{
		Run(TEXT("del #") + Widget->WidgetTree->RootWidget->GetName());
	}
	const IClaireonTool::FToolResult Made = Run(TEXT(
		"CanvasPanel as Base\n"
		"  VerticalBox as Column\n"
		"    Slot.LayoutData = (Offsets=(Left=40,Top=20,Right=300,Bottom=200))\n"
		"    TextBlock as Title\n"
		"      Text = \"One # two\"\n"
		"      Slot.Padding = (Bottom=8)\n"
		"    ProgressBar as Bar\n"
		"      WidgetStyle = (MarqueeImage=(ImageSize=(X=250,Y=30)))\n"
		"  Border as Frame\n"), /*bCompile=*/true);
	if (!TestTrue(TEXT("Make a tree: ") + Made.ErrorMessage + Made.Summary, !Made.bIsError && Made.Summary.Contains(TEXT("compiled: 0 error(s)"))))
	{
		return false;
	}
	const UProgressBar* Bar = Cast<UProgressBar>(Widget->WidgetTree->FindWidget(TEXT("Bar")));
	TestTrue(TEXT("Struct members the text leaves out keep their value"),
		Bar && Bar->GetWidgetStyle().BackgroundImage == GetDefault<UProgressBar>()->GetWidgetStyle().BackgroundImage);
	const FString Text = Read();
	const IClaireonTool::FToolResult Same = Run(Text);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);

	const auto TitleKey = [Widget]
	{
		const UTextBlock* Title = Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("Title")));
		return Title ? FTextInspector::GetKey(Title->GetText()).Get(FString()) : FString();
	};
	const FString Key = TitleKey();
	TestFalse(TEXT("The text can be translated"), Key.IsEmpty());
	const IClaireonTool::FToolResult Moved = Run(TEXT("#Frame\n  #Title\n    Text = \"Three\"\n#Column\n  Image as Icon at 0\n"), /*bCompile=*/true);
	TestTrue(TEXT("Move and insert: ") + Moved.ErrorMessage + Moved.Summary, !Moved.bIsError && Moved.Summary.Contains(TEXT("compiled: 0 error(s)")));
	TestEqual(TEXT("New words keep the localization key"), TitleKey(), Key);
	const FString After = Read();
	TestTrue(TEXT("The title is in the frame: ") + After, After.Contains(TEXT("  Border #Frame\n    TextBlock #Title\n      Text = \"Three\"\n")));
	TestTrue(TEXT("The image is first: ") + After, After.Find(TEXT("Image #Icon")) < After.Find(TEXT("ProgressBar #Bar")) && After.Contains(TEXT("Image #Icon")));

	for (const TCHAR* Wrong : { TEXT("TextBlock"), TEXT("#Nope\n  A = 1"), TEXT("#Frame\n  TextBlock"), TEXT("#Base\n  Nope"), TEXT("#Column\n  #Base"), TEXT("#Base\n  Image as Icon"), TEXT("#Icon\n  Nope = 1") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("#Column\n  Image as Extra\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), After);

	const FString Bound = TEXT(
		"MVVMFieldValueChangedTest #Stats\n"
		"  bOptional = True\n"
		"CanvasPanel #Base\n");
	const IClaireonTool::FToolResult Viewed = Run(TEXT(
		"MVVMFieldValueChangedTest as Stats\n"
		"  bOptional = True\n"
		"#Bar\n"
		"  Percent <- Stats.PropertyFloat, OneTimeToDestination\n"
		"#Title\n"
		"  Text <- KismetTextLibrary.Conv_IntToText(Stats.PropertyInt, MinimumIntegralDigits=3)\n"), /*bCompile=*/true);
	TestTrue(TEXT("View bindings: ") + Viewed.ErrorMessage + Viewed.Summary, !Viewed.bIsError && Viewed.Summary.Contains(TEXT("compiled: 0 error(s)")));
	const FString WithView = Read();
	TestTrue(TEXT("The view model is first: ") + WithView, WithView.StartsWith(Bound));
	TestTrue(TEXT("A binding with a mode: ") + WithView, WithView.Contains(TEXT("  Percent <- Stats.PropertyFloat, OneTimeToDestination\n")));
	TestTrue(TEXT("A conversion: ") + WithView, WithView.Contains(TEXT("  Text <- KismetTextLibrary.Conv_IntToText(Value=Stats.PropertyInt, MinimumIntegralDigits=3)\n")));
	TestFalse(TEXT("View bindings are a valid script"), Run(WithView).bIsError);
	TestEqual(TEXT("View bindings after their own script"), Read(), WithView);
	for (const TCHAR* Wrong : { TEXT("#Bar\n  Percent <- Stats.Nope"), TEXT("#Bar\n  Percent <- Stats.PropertyFloat, Sideways"), TEXT("#Title\n  Text <- Nope(Stats.PropertyInt)"), TEXT("#Stats\n  Nope = 1"), TEXT("MVVMFieldValueChangedTest as Bar") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("#Title\n  Text <- None\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("View bindings after mistakes"), Read(), WithView);
	const IClaireonTool::FToolResult Acted = Run(TEXT(
		"#Stats\n"
		"  if PropertyInt BetweenInclusive 1 5 -> #Bar.SetPercent(InPercent=Stats.PropertyFloat)\n"
		"  if PropertyInt LessThan 0 -> #Bar.SetPercent(0.5), disabled\n"
		"#Column\n"
		"  Button as Click\n"
		"    OnClicked -> Stats.PropertyInt(7)\n"
		"    OnHovered -> #Title.SetRenderOpacity(InOpacity=0.25)\n"), /*bCompile=*/true);
	TestTrue(TEXT("Events and conditions: ") + Acted.ErrorMessage + Acted.Summary, !Acted.bIsError && Acted.Summary.Contains(TEXT("compiled: 0 error(s)")));
	const FString WithActions = Read();
	for (const TCHAR* Part : { TEXT("  if PropertyInt BetweenInclusive 1 5 -> #Bar.SetPercent(InPercent=Stats.PropertyFloat)\n"), TEXT("  if PropertyInt LessThan 0 -> #Bar.SetPercent(InPercent=0.5), disabled\n"),
		TEXT("    OnClicked -> Stats.PropertyInt(PropertyInt=7)\n"), TEXT("    OnHovered -> #Title.SetRenderOpacity(InOpacity=0.25)\n") })
	{
		TestTrue(FString::Printf(TEXT("Has '%s': "), Part) + WithActions, WithActions.Contains(Part));
	}
	TestFalse(TEXT("Events are a valid script"), Run(WithActions).bIsError);
	TestEqual(TEXT("Events after their own script"), Read(), WithActions);
	for (const TCHAR* Wrong : { TEXT("#Click\n  OnNope -> Stats.PropertyInt(1)"), TEXT("#Click\n  OnClicked -> Stats.Nope(1)"), TEXT("#Click\n  OnClicked -> Stats.PropertyInt(Nope=1)"), TEXT("#Click\n  OnClicked -> Stats.PropertyFloat(1)"),
		TEXT("#Stats\n  if PropertyInt Nope 1 -> Stats.PropertyInt(1)"), TEXT("#Stats\n  if PropertyInt Equal -> Stats.PropertyInt(1)"), TEXT("#Click\n  OnPressed -> None") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("#Click\n  OnClicked -> None\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Events after mistakes"), Read(), WithActions);
	TestFalse(TEXT("Remove a condition"), Run(TEXT("#Stats\n  if PropertyInt -> None\n#Click\n  OnHovered -> None\n")).bIsError);
	TestTrue(TEXT("Only the click is left: ") + Read(), !Read().Contains(TEXT("  if ")) && !Read().Contains(TEXT("OnHovered")) && Read().Contains(TEXT("OnClicked -> ")));
	TestFalse(TEXT("Remove the button"), Run(TEXT("del #Click")).bIsError);
	TestEqual(TEXT("Its events are gone too"), Read(), WithView);
	TestFalse(TEXT("Remove a view model"), Run(TEXT("del #Stats")).bIsError);
	TestEqual(TEXT("Its bindings are gone too"), Read(), After);

	const TSharedRef<FJsonObject> VariableArgs = MakeShared<FJsonObject>();
	VariableArgs->SetStringField(TEXT("asset_path"), AssetPath);
	VariableArgs->SetStringField(TEXT("script"), TEXT("var Label text\nvar Health real"));
	const IClaireonTool::FToolResult Variables = Call(TEXT("bp_apply_delta"), VariableArgs);
	TestFalse(TEXT("A variable to bind: ") + Variables.ErrorMessage, Variables.bIsError);
	const IClaireonTool::FToolResult Animated = Run(TEXT(
		"#Title\n"
		"  Text <- Label\n"
		"#Bar\n"
		"  Percent <- GetRenderOpacity\n"
		"Animation as FadeIn\n"
		"  Playback = 0..20\n"
		"  Possessable as Title\n"
		"    FloatTrack\n"
		"      Property = RenderOpacity\n"
		"      Section\n"
		"        Keys = 0: 0 | 10: 1 linear\n"
		"    DoubleVectorTrack\n"
		"      Property = RenderTransformPivot\n"
		"      Section\n"
		"        Keys.Vector.X = 0: 0 | 10: 1\n"
		"  Possessable as Move\n"
		"    Widget = Bar.Slot\n"
		"  EventTrack\n"
		"    Section\n"
		"      Keys = 20: Faded\n"), /*bCompile=*/true);
	TestTrue(TEXT("Bindings and an animation: ") + Animated.ErrorMessage + Animated.Summary, !Animated.bIsError && Animated.Summary.Contains(TEXT("compiled: 0 error(s)")));
	TestEqual(TEXT("Bindings"), Widget->Bindings.Num(), 2);
	TestEqual(TEXT("Animations"), Widget->Animations.Num(), 1);
	const FString WithAnimation = Read();
	for (const TCHAR* Part : { TEXT("  Text <- Label\n"), TEXT("  Percent <- GetRenderOpacity\n"), TEXT("Animation #FadeIn\n"), TEXT("  Playback = 0..20\n"), TEXT("Possessable:TextBlock as Title #"), TEXT("Widget = Bar.Slot\n"), TEXT("Keys = 0: 0 | 10: 1 linear\n"), TEXT("Keys = 20: Faded\n"), TEXT("Property = RenderTransformPivot\n"), TEXT("Keys.Vector.X = 0: 0 | 10: 1") })
	{
		TestTrue(FString::Printf(TEXT("Has '%s': %s"), Part, *WithAnimation), WithAnimation.Contains(Part));
	}
	const IClaireonTool::FToolResult Again = Run(WithAnimation);
	TestFalse(TEXT("Its text runs: ") + Again.ErrorMessage, Again.bIsError);
	TestEqual(TEXT("Animation after its own script"), Read(), WithAnimation);
	for (const TCHAR* Wrong : { TEXT("#Title\n  Nope <- Label"), TEXT("#Title\n  Text <- Nope"), TEXT("#Title\n  Text <- Health.Nope"), TEXT("#Bar\n  Percent <- Label"), TEXT("Animation as FadeIn"), TEXT("Animation as Title"), TEXT("Animation"), TEXT("del Animation #Nope"),
		TEXT("Animation as Label"), TEXT("Animation as Other\n  Possessable as Title\n    DoubleVectorTrack\n      Section"), TEXT("Animation as Other\n  Possessable as Nope"), TEXT("Animation as Other\n  Spawnable:PointLight as X"), TEXT("Animation #FadeIn\n  Possessable as Title\n    FloatTrack\n      Section"), TEXT("Animation as Other\n  EventTrack\n    Section\n      Keys = 0: NewOne\n  Nope = 1") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("#Column\n  Image as Extra\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Animation after mistakes"), Read(), WithAnimation);
	const IClaireonTool::FToolResult Renamed = Run(TEXT("#Title\n  Text <- None\nAnimation #FadeIn as FadeOut\n  Playback = 0..40\n"), /*bCompile=*/true);
	TestTrue(TEXT("Rename and unbind: ") + Renamed.ErrorMessage + Renamed.Summary, !Renamed.bIsError && Renamed.Summary.Contains(TEXT("compiled: 0 error(s)")));
	TestTrue(TEXT("New name: ") + Read(), Read().Contains(TEXT("Animation #FadeOut\n")) && Read().Contains(TEXT("Playback = 0..40\n")) && Widget->Bindings.Num() == 1);
	TestFalse(TEXT("Remove the animation"), Run(TEXT("del Animation #FadeOut")).bIsError);
	TestEqual(TEXT("No animations"), Widget->Animations.Num(), 0);

	TestTrue(TEXT("An empty script changes nothing: "), Run(FString()).Summary.Contains(TEXT("0 widget")));
	TestFalse(TEXT("Remove"), Run(TEXT("del #Column")).bIsError);
	TestNull(TEXT("A removed panel takes its widgets along"), Widget->WidgetTree->FindWidget(TEXT("Bar")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionMaterialInstanceTest, FClarionExtendedTestBase, "ClarionExtended.Material.Instance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionMaterialInstanceTest::RunTest(const FString& Parameters)
{
	const FString Folder = TEXT("/Game/__MCPTests/Auto/");
	const auto CleanAll = [&]
	{
		for (const TCHAR* Name : { TEXT("MI_Layers"), TEXT("M_Layers"), TEXT("ML_Script") })
		{
			AssetPath = Folder + Name;
			Cleanup();
		}
	};
	CleanAll();
	ON_SCOPE_EXIT { CleanAll(); };
	const auto Create = [&](const TCHAR* Name, UClass* Class, UFactory* Factory)
	{
		const TStrongObjectPtr<UFactory> Keep(Factory);
		return FAssetToolsModule::GetModule().Get().CreateAsset(Name, TEXT("/Game/__MCPTests/Auto"), Class, Factory);
	};
	const auto Run = [&](const TCHAR* Name, const FString& Script)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), Folder + Name);
		Args->SetStringField(TEXT("script"), Script);
		return Call(TEXT("material_apply_delta"), Args);
	};
	const auto Read = [&](const TCHAR* Name)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), Folder + Name);
		const IClaireonTool::FToolResult Result = Call(TEXT("material_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	Create(TEXT("ML_Script"), UMaterialFunctionMaterialLayer::StaticClass(), NewObject<UMaterialFunctionMaterialLayerFactory>());
	Create(TEXT("M_Layers"), UMaterial::StaticClass(), NewObject<UMaterialFactoryNew>());
	UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Create(TEXT("MI_Layers"), UMaterialInstanceConstant::StaticClass(), NewObject<UMaterialInstanceConstantFactoryNew>()));
	if (!TestNotNull(TEXT("Instance"), Instance))
	{
		return false;
	}
	const IClaireonTool::FToolResult Layer = Run(TEXT("ML_Script"), TEXT(
		"SetMaterialAttributes as Set\n"
		"  Attributes = Roughness\n"
		"  Roughness <- #Rough\n"
		"ScalarParameter as Rough\n"
		"  ParameterName = Rough\n"
		"MaterialLayerOutput as Out\n"
		"  Input <- #Set\n"));
	TestFalse(TEXT("Make a layer: ") + Layer.ErrorMessage, Layer.bIsError);
	const IClaireonTool::FToolResult Made = Run(TEXT("M_Layers"), TEXT(
		"bUseMaterialAttributes = True\n"
		"MaterialAttributes <- #Switch\n"
		"StaticSwitchParameter as Switch\n"
		"  ParameterName = Layered\n"
		"  True <- #Stack\n"
		"  False <- #Set\n"
		"SetMaterialAttributes as Set\n"
		"  Attributes = Metallic\n"
		"  Metallic <- #Metal\n"
		"ScalarParameter as Metal\n"
		"  ParameterName = Metal\n"
		"MaterialAttributeLayers as Stack\n"
		"  Layer[0] = /Game/__MCPTests/Auto/ML_Script\n"
		"  Layer[1] = /Game/__MCPTests/Auto/ML_Script, /Engine/EngineMaterials/Blends/MLB_Horizontal, \"Top, wet\", hidden\n"));
	if (!TestFalse(TEXT("Make a material: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	const FString Material = Read(TEXT("M_Layers"));
	TestTrue(TEXT("Layers of the material: ") + Material, Material.Contains(TEXT("  Layer[1] = /Game/__MCPTests/Auto/ML_Script.ML_Script, /Engine/EngineMaterials/Blends/MLB_Horizontal.MLB_Horizontal, \"Top, wet\", hidden\n")));
	TestFalse(TEXT("Its text is a valid script"), Run(TEXT("M_Layers"), Material).bIsError);
	TestEqual(TEXT("Material after its own script"), Read(TEXT("M_Layers")), Material);

	const IClaireonTool::FToolResult Set = Run(TEXT("MI_Layers"), TEXT(
		"Parent = /Game/__MCPTests/Auto/M_Layers\n"
		"BasePropertyOverrides.TwoSided = True\n"
		"Metal = 0.5\n"
		"Layered = True\n"
		"Layer[0]\n"
		"  Rough = 0.25\n"
		"Layer[1] = /Game/__MCPTests/Auto/ML_Script\n"
		"Layer[2] = /Game/__MCPTests/Auto/ML_Script, None, \"More\"\n"
		"  Rough = 0.75\n"));
	TestFalse(TEXT("Set an instance: ") + Set.ErrorMessage, Set.bIsError);
	const FString Text = Read(TEXT("MI_Layers"));
	TestEqual(TEXT("Instance"), Text, FString(TEXT(
		"Parent = /Game/__MCPTests/Auto/M_Layers.M_Layers\n"
		"BasePropertyOverrides.TwoSided = True\n"
		"Metal = 0.5\n"
		"Layered = True\n"
		"Layer[0]  # from the parent: /Game/__MCPTests/Auto/ML_Script.ML_Script\n"
		"  Rough = 0.25\n"
		"Layer[1] = /Game/__MCPTests/Auto/ML_Script.ML_Script\n"
		"Layer[2] = /Game/__MCPTests/Auto/ML_Script.ML_Script, \"More\"\n"
		"  Rough = 0.75\n")));
	TestTrue(TEXT("The override is on"), Instance->BasePropertyOverrides.bOverride_TwoSided && Instance->IsTwoSided());
	TestFalse(TEXT("Its text is a valid script"), Run(TEXT("MI_Layers"), Text).bIsError);
	TestEqual(TEXT("Instance after its own script"), Read(TEXT("MI_Layers")), Text);
	for (const TCHAR* Wrong : { TEXT("Nope = 1"), TEXT("Metal = High"), TEXT("Layered = 2"), TEXT("Parent = /Game/__MCPTests/Auto/MI_Layers"), TEXT("Layer[7] = None"), TEXT("del Layer[0]"), TEXT("Layer[1]\n  Metal = 1"), TEXT("BasePropertyOverrides.Nope = 1"), TEXT("Layer[1] = /Engine/EngineMaterials/Blends/MLB_Horizontal") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(TEXT("MI_Layers"), FString(TEXT("Metal = 1\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Instance after mistakes"), Read(TEXT("MI_Layers")), Text);
	const IClaireonTool::FToolResult Cleared = Run(TEXT("MI_Layers"), TEXT("del BasePropertyOverrides.TwoSided\ndel Metal\ndel Layered\ndel Layer[1]\nLayer[1]\n  del Rough\n"));
	TestFalse(TEXT("Reset: ") + Cleared.ErrorMessage, Cleared.bIsError);
	TestEqual(TEXT("Instance after a reset"), Read(TEXT("MI_Layers")), FString(TEXT(
		"Parent = /Game/__MCPTests/Auto/M_Layers.M_Layers\n"
		"Layer[0]  # from the parent: /Game/__MCPTests/Auto/ML_Script.ML_Script\n"
		"  Rough = 0.25\n"
		"Layer[1] = /Game/__MCPTests/Auto/ML_Script.ML_Script, \"More\"\n")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionMaterialScriptTest, FClarionExtendedTestBase, "ClarionExtended.Material.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionMaterialScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/M_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	UMaterial* Material = Cast<UMaterial>(FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("M_Script"), TEXT("/Game/__MCPTests/Auto"), UMaterial::StaticClass(), NewObject<UMaterialFactoryNew>()));
	if (!TestNotNull(TEXT("Material"), Material))
	{
		return false;
	}
	const auto Run = [&](const FString& Script, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(TEXT("material_apply_delta"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("material_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	const TCHAR* Script = TEXT(
		"BlendMode = BLEND_Masked\n"
		"BaseColor <- #Tint\n"
		"OpacityMask <- #Color.A\n"
		"Multiply as Tint\n"
		"  A <- #Color\n"
		"  ConstB = 2\n"
		"VectorParameter as Color\n"
		"  ParameterName = \"Color\"\n"
		"  DefaultValue = (R=1,G=0.5,B=0.25,A=1)\n");
	TestFalse(TEXT("Dry run"), Run(Script, /*bDryRun=*/true).bIsError);
	TestEqual(TEXT("A dry run changes nothing"), Material->GetExpressions().Num(), 0);
	const IClaireonTool::FToolResult Made = Run(Script);
	if (!TestFalse(TEXT("Make a graph: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	TestEqual(TEXT("Expressions"), Material->GetExpressions().Num(), 2);
	TestEqual(TEXT("Blend mode"), Material->BlendMode.GetValue(), BLEND_Masked);
	const FString Text = Read();
	TestTrue(TEXT("Links are read: ") + Text, Text.Contains(TEXT("OpacityMask <- #Color.A\n")) && Text.Contains(TEXT("  A <- #Color\n")));
	const IClaireonTool::FToolResult Same = Run(Text);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);

	const IClaireonTool::FToolResult Inserted = Run(TEXT("Add as Sum\n  A <- #Tint\n  ConstB = 0.1\nBaseColor <- #Sum\n"));
	TestFalse(TEXT("Insert: ") + Inserted.ErrorMessage, Inserted.bIsError);
	for (const UMaterialExpression* Left : Material->GetExpressions())
	{
		for (const UMaterialExpression* Right : Material->GetExpressions())
		{
			const FIntPoint Away(FMath::Abs(Left->MaterialExpressionEditorX - Right->MaterialExpressionEditorX), FMath::Abs(Left->MaterialExpressionEditorY - Right->MaterialExpressionEditorY));
			TestTrue(TEXT("Expressions do not lie on each other"), Left == Right || Away.X >= 200 || Away.Y >= 100);
		}
	}
	const FString After = Read();
	for (const TCHAR* Wrong : { TEXT("Nope"), TEXT("#Nope\n  A = 1"), TEXT("BaseColor <- #Nope"), TEXT("Nope <- #Tint"), TEXT("#Tint\n  A <- #Color.X"), TEXT("#Tint\n  Nope <- #Color"), TEXT("#Tint\n  A <- #Sum"), TEXT("Add as Tint"), TEXT("#Tint\n  Nope = 1"), TEXT("BlendMode = Nope") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("Constant as Extra\nRoughness <- #Extra\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), After);

	// Math in a link makes expressions
	const IClaireonTool::FToolResult Math = Run(TEXT("Metallic <- lerp(#Color.R, 1 - 0.5, saturate(sin(uv(UTiling=4).x * 6) + 2))\nRoughness <- 0.2 + 0.1 * 2\nSpecular <- (#Color.G - 1) / -2 ^ 2"));
	TestFalse(TEXT("Math: ") + Math.ErrorMessage, Math.bIsError);
	const FString WithMath = Read();
	for (const TCHAR* Part : { TEXT("Metallic <- #LinearInterpolate_0\n"), TEXT("  ConstB = 0.5\n"), TEXT("  A <- #Color.R\n"), TEXT("  Alpha <- #Saturate_0\n"), TEXT("  UTiling = 4\n"), TEXT("  R = 0.4\n"), TEXT("ComponentMask #"), TEXT("  A <- #Color.G\n") })
	{
		TestTrue(FString::Printf(TEXT("Math has '%s': %s"), Part, *WithMath), WithMath.Contains(Part));
	}
	for (const TCHAR* Wrong : { TEXT("0.5 +"), TEXT("Nope(1)"), TEXT("(1 + 2"), TEXT("saturate(1, 2)"), TEXT("#Nope * 2"), TEXT("1 2"), TEXT("rgb(1, 2)"), TEXT("lerp(1, 2, Nope=3)"), TEXT("lerp(1") })
	{
		TestTrue(FString::Printf(TEXT("Refused math: %s"), Wrong), Run(FString(TEXT("Specular <- ")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Text after wrong math"), Read(), WithMath);
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo of math"), Read(), After);

	TestFalse(TEXT("Remove"), Run(TEXT("del #Sum\nBaseColor <- #Tint")).bIsError);
	TestEqual(TEXT("Text after the way back"), Read(), Text);

	const IClaireonTool::FToolResult Code = Run(TEXT("Custom as Code\n  Code = \"\treturn A + B;\"\n  Inputs = ((InputName=\"A\"),(InputName=\"B\"))\n  A <- #Color\n  B <- #Tint"));
	TestFalse(TEXT("Custom code: ") + Code.ErrorMessage, Code.bIsError);
	TestFalse(TEXT("New list of inputs"), Run(TEXT("#Code\n  Inputs = ((InputName=\"B\"),(InputName=\"C\"))")).bIsError);
	const FString Custom = Read();
	TestTrue(TEXT("The link of the input that stays: ") + Custom, Custom.Contains(TEXT("  B <- #Tint\n")) && Custom.Contains(TEXT("\"\treturn")) && !Custom.Contains(TEXT("Expression=")));
	TestFalse(TEXT("Remove the code"), Run(TEXT("del #Code")).bIsError);

	const IClaireonTool::FToolResult Attributes = Run(TEXT("SetMaterialAttributes as Put\n  Attributes = BaseColor, Roughness\n  BaseColor <- #Tint\nGetMaterialAttributes as Take\n  Attributes = Normal, BaseColor\n  Input <- #Put\nAdd as Last\n  A <- #Take.BaseColor"));
	TestFalse(TEXT("Material attributes: ") + Attributes.ErrorMessage, Attributes.bIsError);
	TestFalse(TEXT("Other attributes"), Run(TEXT("#Put\n  Attributes = Metallic, BaseColor\n#Take\n  Attributes = BaseColor")).bIsError);
	const FString Nodes = Read();
	TestTrue(TEXT("Links follow their attribute: ") + Nodes, Nodes.Contains(TEXT("  BaseColor <- #Tint\n")) && Nodes.Contains(TEXT("  A <- #Take.BaseColor\n")));
	TestFalse(TEXT("Remove them"), Run(TEXT("del #Last\ndel #Take\ndel #Put")).bIsError);

	// Names of the engine, as in the text of another material
	const IClaireonTool::FToolResult Pasted = Run(TEXT("Add #Add_0\n  A <- #Add_1\nAdd #Add_1\n  ConstA = 3\ndel #Add_0\ndel #Add_1\nAdd #Add_0\n  ConstA = 4"));
	TestFalse(TEXT("Paste: ") + Pasted.ErrorMessage, Pasted.bIsError);
	TestTrue(TEXT("The pasted name stays"), Read().Contains(TEXT("Add #Add_0\n  ConstA = 4\n")));
	TestFalse(TEXT("Remove the paste"), Run(TEXT("del #Add_0")).bIsError);
	TestEqual(TEXT("Text after the way back"), Read(), Text);

	const IClaireonTool::FToolResult Boxed = Run(TEXT("Comment as Note\n  Text = \"One\\nTwo\"\n  Nodes = #Tint, #Color, #Extra\nConstant as Extra\nRoughness <- #Extra"));
	TestFalse(TEXT("Comment box: ") + Boxed.ErrorMessage, Boxed.bIsError);
	const FString WithBox = Read();
	TestTrue(TEXT("The box is around its nodes: ") + WithBox, WithBox.Contains(TEXT("Comment #Note\n")) && WithBox.Contains(TEXT("  Nodes = #Tint, #Color, #Extra\n")) && WithBox.Contains(TEXT("One\\nTwo")));
	TestFalse(TEXT("Run its text"), Run(WithBox).bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), WithBox);
	TestFalse(TEXT("Another set of nodes"), Run(TEXT("#Note\n  Nodes = #Extra")).bIsError);
	TestTrue(TEXT("A smaller box: ") + Read(), Read().Contains(TEXT("  Nodes = #Extra\n")));
	TestTrue(TEXT("Refused: a link to a comment"), Run(TEXT("BaseColor <- #Note")).bIsError);
	TestTrue(TEXT("Refused: unknown nodes"), Run(TEXT("#Note\n  Nodes = #Nope")).bIsError);
	TestFalse(TEXT("Remove the box"), Run(TEXT("del #Note\ndel #Extra")).bIsError);
	TestEqual(TEXT("Text without the box"), Read(), Text);

	// The node between those of a box is not its own, nor is what feeds the box
	const IClaireonTool::FToolResult Apart = Run(TEXT("Roughness <- #Last\nOneMinus as Last\n  Input <- #Middle\nOneMinus as Middle\n  Input <- #First\nOneMinus as First\n  Input <- #Source\nConstant as Source\nConstant as Free\n"
		"Comment as Outer\n  Nodes = #Last, #First, #Free\nComment as Inner\n  Nodes = #Last, #First\n"));
	TestFalse(TEXT("Boxes apart: ") + Apart.ErrorMessage, Apart.bIsError);
	TestTrue(TEXT("Each box has its nodes: ") + Read(), Read().Contains(TEXT("Comment #Outer\n  Nodes = #Last, #First, #Free\n")) && Read().Contains(TEXT("Comment #Inner\n  Nodes = #Last, #First\n")));
	TestFalse(TEXT("Remove the boxes"), Run(TEXT("del #Outer\ndel #Inner\ndel #Last\ndel #Middle\ndel #First\ndel #Source\ndel #Free")).bIsError);
	TestEqual(TEXT("Text without the boxes"), Read(), Text);

	// Collapsed nodes keep their links, over pins that are made
	const IClaireonTool::FToolResult Collapsed = Run(TEXT("Composite as Group\n  Nodes = #Tint"));
	TestFalse(TEXT("Collapse: ") + Collapsed.ErrorMessage, Collapsed.bIsError);
	const FString Grouped = Read();
	for (const TCHAR* Part : { TEXT("BaseColor <- #Group.BaseColor\n"), TEXT("Composite #Group\n"), TEXT("  Inputs = Color\n"), TEXT("  Outputs = BaseColor\n"), TEXT("  Nodes = #Tint\n"), TEXT("  Color <- #Color\n"), TEXT("  Outputs.BaseColor <- #Tint\n"), TEXT("  A <- #Group.Inputs.Color\n") })
	{
		TestTrue(FString::Printf(TEXT("Has '%s': %s"), Part, *Grouped), Grouped.Contains(Part));
	}
	TestTrue(TEXT("Parts of a composite have no nodes of their own"), !Grouped.Contains(TEXT("PinBase")) && !Grouped.Contains(TEXT("Reroute")));
	const IClaireonTool::FToolResult Again = Run(Grouped, /*bDryRun=*/false);
	TestFalse(TEXT("Run its text: ") + Again.ErrorMessage, Again.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Grouped);
	{
		const TGuardValue<FString> Path(AssetPath, AssetPath + TEXT("_Paste"));
		Cleanup();
		FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("M_Script_Paste"), TEXT("/Game/__MCPTests/Auto"), UMaterial::StaticClass(), NewObject<UMaterialFactoryNew>());
		const IClaireonTool::FToolResult Copied = Run(Grouped);
		TestFalse(TEXT("Paste a composite: ") + Copied.ErrorMessage, Copied.bIsError);
		TestEqual(TEXT("Text of the other asset"), Read(), Grouped);
		Cleanup();
	}
	{
		FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
		Resource->FinishCompilation();
		TestEqual(TEXT("Compiles: ") + FString::Join(Resource->GetCompileErrors(), TEXT(", ")), Resource->GetCompileErrors().Num(), 0);
	}
	// One in another, a link into it goes through both
	const IClaireonTool::FToolResult Nested = Run(TEXT("Add as Deep\n  ConstB = 1\nComposite as Inner\n  Nodes = #Deep\n#Group\n  Nodes += #Inner\n#Deep\n  A <- #Color.A\nRoughness <- #Deep"));
	TestFalse(TEXT("Nested: ") + Nested.ErrorMessage, Nested.bIsError);
	const FString Deep = Read();
	for (const TCHAR* Part : { TEXT("Roughness <- #Group.Roughness\n"), TEXT("  Outputs.Roughness <- #Inner.Roughness\n"), TEXT("  Color 2 <- #Color.A\n"), TEXT("  Color <- #Group.Inputs.Color 2\n"), TEXT("  A <- #Inner.Inputs.Color\n"), TEXT("  Nodes = #Tint, #Inner\n") })
	{
		TestTrue(FString::Printf(TEXT("Has '%s': %s"), Part, *Deep), Deep.Contains(Part));
	}
	TestFalse(TEXT("Run the nested text"), Run(Deep).bIsError);
	TestEqual(TEXT("Nested text after its own script"), Read(), Deep);
	for (const TCHAR* Wrong : { TEXT("#Inner\n  Nodes = #Group"), TEXT("#Group\n  Nodes = #Group"), TEXT("#Group\n  Nodes = #Nope"), TEXT("Metallic <- #Group.Nope"), TEXT("#Group\n  Nope <- #Color"), TEXT("#Group\n  Color <- #Group.BaseColor"), TEXT("Composite as Bare\nMetallic <- #Bare") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), Deep);
	TestFalse(TEXT("Pins by name"), Run(TEXT("#Group\n  Inputs = Extra, Color")).bIsError);
	TestTrue(TEXT("A pin that stays keeps its links, one that goes has none: ") + Read(), Read().Contains(TEXT("  Inputs = Extra, Color\n")) && Read().Contains(TEXT("  A <- #Group.Inputs.Color\n")) && !Read().Contains(TEXT("Color 2")));
	TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("Text after undo"), Read(), Deep);
	const IClaireonTool::FToolResult Expanded = Run(TEXT("del #Group\ndel #Inner\ndel #Deep"));
	TestFalse(TEXT("Expand: ") + Expanded.ErrorMessage, Expanded.bIsError);
	TestEqual(TEXT("Text after the way back"), Read(), Text);
	TestEqual(TEXT("No parts are left"), Material->GetExpressions().Num(), 2);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionNiagaraScriptTest, FClarionExtendedTestBase, "ClarionExtended.Niagara.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionNiagaraScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/NS_Script");
	Cleanup();
	UNiagaraSystem* System = NewObject<UNiagaraSystem>(CreatePackage(*AssetPath), TEXT("NS_Script"), RF_Public | RF_Standalone | RF_Transactional);
	ON_SCOPE_EXIT
	{
		// A compile in the background still reads the system
		System->WaitForCompilationComplete(/*bIncludingGPUShaders=*/false, /*bShowProgress=*/false);
		Cleanup();
	};
	UNiagaraSystemFactoryNew::InitializeSystem(System, true);
	const auto Run = [&](const FString& Script, bool bDryRun = false, bool bCompile = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		Args->SetBoolField(TEXT("compile"), bCompile);
		return Call(TEXT("niagara_apply_delta"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("niagara_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	const FString Empty = Read();
	const TCHAR* Script = TEXT(
		"User.Tint:color = (R=1,G=0.5,B=0.25,A=1)\n"
		"User.Rate:float = 25\n"
		"Emitter as Sparks\n"
		"  bLocalSpace = true\n"
		"  EmitterUpdate\n"
		"    EmitterState\n"
		"    SpawnRate\n"
		"      SpawnRate <- User.Rate\n"
		"  ParticleSpawn\n"
		"    InitializeParticle\n"
		"      Lifetime = 2.5\n"
		"      Color <- User.Tint\n"
		"    SetParameters\n"
		"      Particles.Heat:float = 3\n"
		"    AddVelocity\n"
		"      Velocity <- RandomRangeVector\n"
		"        Minimum = (X=-10,Y=-10,Z=50)\n"
		"  ParticleUpdate\n"
		"    ParticleState\n"
		"    ScaleColor\n"
		"      Scale Alpha <- FloatFromCurve\n"
		"        FloatCurve <- NiagaraDataInterfaceCurve\n"
		"          Curve = 0: 1 | 0.5: 0.25 linear | 1: 0\n"
		"    SolveForcesAndVelocity\n"
		"  SpriteRenderer\n"
		"    Alignment = VelocityAligned\n"
		"    ColorBinding = Particles.Heat\n");
	const IClaireonTool::FToolResult Dry = Run(Script, /*bDryRun=*/true);
	TestFalse(TEXT("Dry run: ") + Dry.ErrorMessage, Dry.bIsError);
	TestEqual(TEXT("A dry run changes nothing"), Read(), Empty);
	const IClaireonTool::FToolResult Made = Run(Script, /*bDryRun=*/false, /*bCompile=*/true);
	if (!TestFalse(TEXT("Make a system: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	TestTrue(TEXT("Compiles: ") + Made.Summary, Made.Data->GetBoolField(TEXT("compiled")));
	const FString Text = Read();
	for (const TCHAR* Part : { TEXT("User.Rate:float = 25\n"), TEXT("SpawnRate <- User.Rate\n"), TEXT("Lifetime = 2.5\n"), TEXT("Particles.Heat:float = 3\n"), TEXT("Velocity <- RandomRangeVector #"), TEXT("Minimum = (X=-10,Y=-10,Z=50)\n"), TEXT("Curve = 0: 1 | 0.5: 0.25 linear | 1: 0\n"), TEXT("ColorBinding = Particles.Heat\n") })
	{
		TestTrue(FString::Printf(TEXT("Has '%s': %s"), Part, *Text), Text.Contains(Part));
	}
	const IClaireonTool::FToolResult Same = Run(Text);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);
	{
		// The text makes the same in another asset
		const TGuardValue<FString> Path(AssetPath, AssetPath + TEXT("_Paste"));
		Cleanup();
		UNiagaraSystem* Other = NewObject<UNiagaraSystem>(CreatePackage(*AssetPath), TEXT("NS_Script_Paste"), RF_Public | RF_Standalone | RF_Transactional);
		UNiagaraSystemFactoryNew::InitializeSystem(Other, true);
		const IClaireonTool::FToolResult Pasted = Run(Text);
		TestFalse(TEXT("Paste into another asset: ") + Pasted.ErrorMessage, Pasted.bIsError);
		TestEqual(TEXT("Text of the other asset"), WithoutIds(Read()), WithoutIds(Text));
		Other->WaitForCompilationComplete(/*bIncludingGPUShaders=*/false, /*bShowProgress=*/false);
		Cleanup();
	}

	for (const TCHAR* Wrong : { TEXT("Nope"), TEXT("#Nope"), TEXT("ParticleUpdate"), TEXT("#Sparks\n  Nope"), TEXT("#Sparks\n  Nope = 1"), TEXT("#Sparks\n  ParticleUpdate\n    Nope"), TEXT("#Sparks\n  ParticleUpdate\n    SpawnRate"),
		TEXT("#SpawnRate\n  Nope = 1"), TEXT("#SpawnRate\n  SpawnRate = fast"), TEXT("#SpawnRate\n  SpawnRate <- User.Nope"), TEXT("#SpawnRate\n  SpawnRate <- User.Tint"), TEXT("#SpawnRate\n  SpawnRate <- RandomRangeVector"),
		TEXT("#InitializeParticle\n  Lifetime Mode = Nope"), TEXT("#ScaleColor\n  Scale Alpha <- FloatFromCurve\n    FloatCurve <- NiagaraDataInterfaceCurve\n      Curve = 0"), TEXT("User.New = 1"), TEXT("User.Rate:int = 1"), TEXT("SystemUpdate\n  #SpawnRate") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("User.Extra:float = 1\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), Text);

	const IClaireonTool::FToolResult Edit = Run(TEXT("#Sparks\n  ParticleUpdate\n    #ScaleColor at 0\n#SpawnRate\n  SpawnRate = 40\n#AddVelocity\n  del Velocity\n#ParticleState\n  Enabled = false"));
	TestFalse(TEXT("Edit: ") + Edit.ErrorMessage, Edit.bIsError);
	const FString Edited = Read();
	TestTrue(TEXT("Moved module: ") + Edited, Edited.Contains(TEXT("  ParticleUpdate\n    ScaleColor #")));
	TestTrue(TEXT("Value instead of a link"), Edited.Contains(TEXT("      SpawnRate = 40\n")));
	TestFalse(TEXT("The dynamic input is gone"), Edited.Contains(TEXT("RandomRangeVector")));
	TestTrue(TEXT("Disabled module"), Edited.Contains(TEXT("      Enabled = false\n")));
	TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("Text after undo"), Read(), Text);

	const IClaireonTool::FToolResult Parts = Run(TEXT("#Sparks\n  EventHandler as Hit\n    SpawnNumber = 3\n    ScaleColor\n  SimulationStage as Pass\n    NumIterations = 2\n    SetParameters\n      Particles.Heat:float = 1"));
	TestFalse(TEXT("Event and stage: ") + Parts.ErrorMessage, Parts.bIsError);
	const FString WithParts = Read();
	TestTrue(TEXT("Event and stage are read: ") + WithParts, WithParts.Contains(TEXT("SpawnNumber = 3\n")) && WithParts.Contains(TEXT("SimulationStage #")));
	TestFalse(TEXT("Remove"), Run(TEXT("del #Sparks\ndel User.Tint\ndel User.Rate")).bIsError);
	TestEqual(TEXT("Text after the way back"), Read(), Empty);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionMetaSoundScriptTest, FClarionExtendedTestBase, "ClarionExtended.MetaSound.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionMetaSoundScriptTest::RunTest(const FString& Parameters)
{
	const FString Path = TEXT("/Game/__MCPTests/Auto/MS_Script");
	const FString PresetPath = TEXT("/Game/__MCPTests/Auto/MS_Preset");
	const auto CleanupAll = [&]
	{
		for (const FString& Each : { PresetPath, Path })
		{
			AssetPath = Each;
			Cleanup();
		}
	};
	CleanupAll();
	ON_SCOPE_EXIT { CleanupAll(); };
	const auto Tool = [&](const TCHAR* Name, const FString& Target, const FString& Script = FString(), bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), Target);
		if (!Script.IsEmpty())
		{
			Args->SetStringField(TEXT("script"), Script);
			Args->SetBoolField(TEXT("dry_run"), bDryRun);
		}
		return Call(Name, Args);
	};
	const auto Run = [&](const FString& Script) { return Tool(TEXT("metasound_apply_delta"), Path, Script); };
	const auto Read = [&](const FString& Target)
	{
		const IClaireonTool::FToolResult Result = Tool(TEXT("metasound_get_text"), Target);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};

	for (const FString& Each : { Path, PresetPath })
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), Each);
		Args->SetStringField(TEXT("asset_class"), TEXT("MetaSoundSource"));
		const IClaireonTool::FToolResult Created = Call(TEXT("asset_create"), Args);
		if (!TestFalse(TEXT("Create: ") + Created.ErrorMessage, Created.bIsError))
		{
			return false;
		}

	}
	const FString Empty = Read(Path);
	const FString Script = TEXT("Inputs.Gain:Float = 0.5\nInputs.Loop Sound:Bool constructor = true\nVariables.Last:Float = 2\n")
		TEXT("Sine.Audio as Tone\n  Frequency = 220\nMultiply.Audio_by_Float as Volume\n  PrimaryOperand <- #Tone.Audio\n  AdditionalOperands <- Inputs.Gain\n  NodeComment = \"Loudness\"\n")
		TEXT("Multiply.Float as Twice\n  PrimaryOperand <- Variables.Last.Delayed\nVariables.Last <- #Twice.Out\nOutputs.Level:Float <- #Twice.Out\nOutputs.UE.OutputFormat.Mono.Audio:0 <- #Volume.Out\n");
	const IClaireonTool::FToolResult Dry = Tool(TEXT("metasound_apply_delta"), Path, Script, /*bDryRun=*/true);
	TestFalse(TEXT("Dry run: ") + Dry.ErrorMessage, Dry.bIsError);
	TestEqual(TEXT("Text after a dry run"), Read(Path), Empty);
	const IClaireonTool::FToolResult Made = Run(Script);
	TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError);
	const FString Text = Read(Path);
	for (const TCHAR* Part : { TEXT("Inputs.Gain:Float = 0.5\n"), TEXT("Inputs.Loop Sound:Bool constructor = True\n"), TEXT("Variables.Last:Float = 2\n"), TEXT("  Frequency = 220\n"), TEXT("  AdditionalOperands <- Inputs.Gain\n"),
		TEXT("  NodeComment = \"Loudness\"\n"), TEXT("  PrimaryOperand <- Variables.Last.Delayed\n"), TEXT("Variables.Last <- #"), TEXT("Outputs.Level:Float <- #"), TEXT("Outputs.UE.OutputFormat.Mono.Audio:0 <- #") })
	{
		TestTrue(FString::Printf(TEXT("Text has '%s': %s"), Part, *Text), Text.Contains(Part));
	}
	TestFalse(TEXT("Text as a script"), Run(Text).bIsError);
	TestEqual(TEXT("Text after its own script"), Read(Path), Text);

	// Nodes of one sound do not lie on each other
	const IMetaSoundDocumentInterface* Sound = Cast<IMetaSoundDocumentInterface>(LoadObject<UObject>(nullptr, *Path));
	if (!TestNotNull(TEXT("Sound"), Sound))
	{
		return false;
	}
	TMap<FString, FVector2D> Places;
	for (const FMetasoundFrontendNode& Node : Sound->GetConstDocument().RootGraph.GetConstDefaultGraph().Nodes)
	{
		const FMetasoundFrontendClass* Class = Sound->GetConstDocument().Dependencies.FindByPredicate([&Node](const FMetasoundFrontendClass& Each) { return Each.ID == Node.ClassID; });
		if (!Class || Class->Metadata.GetType() == EMetasoundFrontendClassType::Input || Class->Metadata.GetType() == EMetasoundFrontendClassType::Variable)
		{
			continue;
		}
		TestEqual(FString::Printf(TEXT("Places of '%s'"), *Node.Name.ToString()), Node.Style.Display.Locations.Num(), 1);
		for (const TPair<FGuid, FVector2D>& Location : Node.Style.Display.Locations)
		{
			for (const TPair<FString, FVector2D>& Other : Places)
			{
				TestFalse(FString::Printf(TEXT("'%s' lies on '%s'"), *Node.Name.ToString(), *Other.Key), FMath::Abs(Other.Value.X - Location.Value.X) < 100 && FMath::Abs(Other.Value.Y - Location.Value.Y) < 40);
			}
			Places.Add(Node.Name.ToString() + Node.GetID().ToString(), Location.Value);
		}
	}

	FString Tone;
	Text.Split(TEXT("Sine.Audio #"), nullptr, &Tone);
	Tone = Tone.Left(8);
	const TPair<const TCHAR*, const TCHAR*> Mistakes[] = {
		{ TEXT("Sine.Audoi as A\n"), TEXT("Sine.Audio") },
		{ TEXT("#%s\n  Frequncy = 1\n"), TEXT("Frequency:Float") },
		{ TEXT("#%s\n  Frequency <- #%s.Audio\n"), TEXT("loop") },
		{ TEXT("Multiply.Float as B\n  PrimaryOperand <- #%s.Audio\n"), TEXT("cannot connect") },
		{ TEXT("#%s\n  Frequency = loud\n"), TEXT("no value of the type 'Float'") },
		{ TEXT("Inputs.New = 1\n"), TEXT("needs a type") },
		{ TEXT("Inputs.Gain:Int32 = 1\n"), TEXT("is Float") },
		{ TEXT("del Outputs.UE.OutputFormat.Mono.Audio:0\n"), TEXT("interface") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Mistake : Mistakes)
	{
		const IClaireonTool::FToolResult Wrong = Run(FString(Mistake.Key).Replace(TEXT("%s"), *Tone));
		TestTrue(FString::Printf(TEXT("'%s' says '%s': %s"), Mistake.Key, Mistake.Value, *Wrong.ErrorMessage), Wrong.bIsError && Wrong.ErrorMessage.Contains(Mistake.Value) && Wrong.ErrorMessage.Contains(TEXT("script line")));
	}
	TestEqual(TEXT("Text after mistakes"), Read(Path), Text);

	const IClaireonTool::FToolResult Edited = Run(FString::Printf(TEXT("#%s\n  del Frequency\ndel Inputs.Loop Sound\nOutputs.Level <- Inputs.Gain\nVariables.Last <- None\nOutputFormat = Stereo\n"), *Tone));
	TestFalse(TEXT("Edit: ") + Edited.ErrorMessage, Edited.bIsError);
	const FString After = Read(Path);
	TestTrue(TEXT("Edited: ") + After, !After.Contains(TEXT("Frequency")) && !After.Contains(TEXT("Loop Sound")) && !After.Contains(TEXT("Variables.Last <-"))
		&& After.Contains(TEXT("Outputs.Level:Float <- Inputs.Gain\n")) && After.Contains(TEXT("OutputFormat = Stereo\n")));

	const IClaireonTool::FToolResult Boxed = Run(FString::Printf(TEXT("Comment as Box\n  Text = \"Loud\\npart\"\n  Color = (R=1.000000,G=0.000000,B=0.000000,A=1.000000)\n  Nodes = #%s\n"), *Tone));
	TestFalse(TEXT("Comment: ") + Boxed.ErrorMessage, Boxed.bIsError);
	const FString WithBox = Read(Path);
	TestTrue(TEXT("Comment text: ") + WithBox, WithBox.Contains(FString::Printf(TEXT("  Text = \"Loud\\npart\"\n  Color = (R=1.000000,G=0.000000,B=0.000000,A=1.000000)\n  Nodes = #%s\n"), *Tone)));
	FString Box;
	WithBox.Split(TEXT("Comment #"), nullptr, &Box);
	TestTrue(TEXT("Link of a comment"), Run(FString::Printf(TEXT("#%s\n  In <- Inputs.Gain\n"), *Box.Left(8))).bIsError);
	TestFalse(TEXT("Delete the comment"), Run(FString::Printf(TEXT("del #%s\n"), *Box.Left(8))).bIsError);
	TestEqual(TEXT("Text without the comment"), Read(Path), After);

	const auto RunPreset = [&](const FString& Lines) { return Tool(TEXT("metasound_apply_delta"), PresetPath, Lines); };
	const IClaireonTool::FToolResult Preset = RunPreset(FString::Printf(TEXT("Preset = %s\nInputs.Gain = 0.25\n"), *Path));
	TestFalse(TEXT("Preset: ") + Preset.ErrorMessage, Preset.bIsError);
	TestTrue(TEXT("Preset text: ") + Read(PresetPath), Read(PresetPath).Contains(FString::Printf(TEXT("Preset = %s\n"), *Path)) && Read(PresetPath).Contains(TEXT("Inputs.Gain:Float = 0.25\n")));
	TestTrue(TEXT("Output format of a preset"), RunPreset(TEXT("OutputFormat = Stereo\n")).ErrorMessage.Contains(TEXT("of its parent")));
	TestTrue(TEXT("Node in a preset"), RunPreset(TEXT("Sine.Audio as A\n")).bIsError);
	TestFalse(TEXT("Inherit"), RunPreset(TEXT("del Inputs.Gain\n")).bIsError);
	TestTrue(TEXT("Inherited: ") + Read(PresetPath), Read(PresetPath).Contains(TEXT("# inherited: Gain:Float")));
	TestFalse(TEXT("From preset"), RunPreset(TEXT("Preset = None\n")).bIsError);
	TestFalse(TEXT("No preset: ") + Read(PresetPath), Read(PresetPath).Contains(TEXT("Preset =")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionPCGScriptTest, FClarionExtendedTestBase, "ClarionExtended.PCG.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionPCGScriptTest::RunTest(const FString& Parameters)
{
	// The graph a subgraph node runs
	AssetPath = TEXT("/Game/__MCPTests/Auto/PCG_Inner");
	Cleanup();
	UPCGGraph* Inner = NewObject<UPCGGraph>(CreatePackage(*AssetPath), TEXT("PCG_Inner"), RF_Public | RF_Standalone | RF_Transactional);
	AssetPath = TEXT("/Game/__MCPTests/Auto/PCG_Script");
	Cleanup();
	ON_SCOPE_EXIT
	{
		Cleanup();
		AssetPath = TEXT("/Game/__MCPTests/Auto/PCG_Inner");
		Cleanup();
	};
	UPCGGraph* Graph = NewObject<UPCGGraph>(CreatePackage(*AssetPath), TEXT("PCG_Script"), RF_Public | RF_Standalone | RF_Transactional);
	const auto RunOn = [&](const UPCGGraph* Target, const FString& Script, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), Target->GetOutermost()->GetName());
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(TEXT("pcg_apply_delta"), Args);
	};
	const auto Run = [&](const FString& Script) { return RunOn(Graph, Script); };
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("pcg_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	const IClaireonTool::FToolResult InnerMade = RunOn(Inner, TEXT("Parameters.Amount:float = 1\nParameters.Tag:name = Old\nOutput\n  Out <- #Input.In"));
	TestFalse(TEXT("Inner graph: ") + InnerMade.ErrorMessage, InnerMade.bIsError);

	const FString Empty = Read();
	const TCHAR* Script = TEXT(
		"bUseHierarchicalGeneration = true\n"
		"Parameters.Density:double = 0.5\n"
		"Parameters.Names:string[] = (\"a\",\"b\")\n"
		"SurfaceSampler as Points\n"
		"  PointsPerSquaredMeter = 0.25\n"
		"  Surface <- #Input.In\n"
		"  PointsPerSquaredMeter <- #Density.Density\n"
		"UserParameterGet as Density\n"
		"  Parameter = Density\n"
		"MetadataMaths as Half\n"
		"  NodeTitle = \"Half of it\"\n"
		"  Operation = Multiply\n"
		"  InB:Double = 0.5\n"
		"  InA <- #Points.Out\n"
		"Subgraph as Sub\n"
		"  Subgraph = /Game/__MCPTests/Auto/PCG_Inner\n"
		"  Parameters.Amount = 3\n"
		"  In <- #Half.Out\n"
		"Output\n"
		"  Out <- #Half.Out, #Sub.Out\n");
	TestFalse(TEXT("Dry run"), RunOn(Graph, Script, /*bDryRun=*/true).bIsError);
	TestEqual(TEXT("A dry run changes nothing"), Read(), Empty);
	const IClaireonTool::FToolResult Made = Run(Script);
	if (!TestFalse(TEXT("Make a graph: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	const FString Text = Read();
	for (const TCHAR* Part : { TEXT("bUseHierarchicalGeneration = true\n"), TEXT("Parameters.Density:double = 0.5\n"), TEXT("Parameters.Names:string[] = (\"a\",\"b\")\n"), TEXT("SurfaceSampler #Points\n"), TEXT("  Parameter = Density\n"),
		TEXT("  InB:Double = 0.5\n"), TEXT("  NodeTitle = \"Half of it\"\n"), TEXT("  Subgraph = /Game/__MCPTests/Auto/PCG_Inner.PCG_Inner\n"), TEXT("  Parameters.Amount = 3\n"), TEXT("  Out <- #Half.Out, #Sub.Out\n") })
	{
		TestTrue(FString::Printf(TEXT("Has '%s': %s"), Part, *Text), Text.Contains(Part));
	}
	TestFalse(TEXT("A parameter that is not overridden is left out"), Text.Contains(TEXT("Parameters.Tag")));
	TestFalse(TEXT("The subgraph instance has lines of its own"), Text.Contains(TEXT("SubgraphInstance")));
	const IClaireonTool::FToolResult Same = Run(Text);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);

	for (const TCHAR* Wrong : { TEXT("Nope"), TEXT("#Nope"), TEXT("#Points\n  Nope = 1"), TEXT("#Points\n  Nope <- #Half.Out"), TEXT("#Points\n  Surface <- #Nope.Out"), TEXT("#Points\n  Surface <- #Half.Nope"), TEXT("#Points\n  Surface <- #Sub.Out"),
		TEXT("Parameters.New = 1"), TEXT("Parameters.Density:bool = true"), TEXT("del Parameters.Density"), TEXT("#Density\n  Parameter = Nope"), TEXT("#Sub\n  Parameters.Nope = 1"), TEXT("#Sub\n  Subgraph = /Game/Nope"),
		TEXT("#Sub\n  Subgraph = /Game/__MCPTests/Auto/PCG_Script"), TEXT("#Half\n  InB:Nope = 1"), TEXT("del #Output"), TEXT("SurfaceSampler as Points"), TEXT("#Points\n  SurfaceSampler") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("Parameters.Extra:float = 1\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), Text);

	const IClaireonTool::FToolResult Edit = Run(TEXT("Output\n  Out <- #Sub.Out\n#Half\n  InB:Vector = (X=1,Y=2,Z=3)\n#Sub\n  del Parameters.Amount\n#Points\n  PointsPerSquaredMeter <- None\ndel #Density\ndel Parameters.Density"));
	TestFalse(TEXT("Edit: ") + Edit.ErrorMessage, Edit.bIsError);
	const FString Edited = Read();
	TestTrue(TEXT("One link is left: ") + Edited, Edited.Contains(TEXT("  Out <- #Sub.Out\n")));
	TestTrue(TEXT("Another type of a pin value"), Edited.Contains(TEXT("  InB:Vector = ")));
	TestFalse(TEXT("The override is gone"), Edited.Contains(TEXT("Parameters.Amount")));
	TestFalse(TEXT("The parameter is gone"), Edited.Contains(TEXT("Density")));
	TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
	TestEqual(TEXT("Text after undo"), Read(), Text);

	const IClaireonTool::FToolResult Named = Run(TEXT("NamedRerouteDeclaration as Shared\n  In <- #Points.Out\nNamedRerouteUsage as Use\n  Declaration <- #Shared\n#Half\n  InA <- #Use.Out"));
	TestFalse(TEXT("Named reroute: ") + Named.ErrorMessage, Named.bIsError);
	TestTrue(TEXT("Named reroute is read: ") + Read(), Read().Contains(TEXT("NamedRerouteUsage #Use\n  Declaration <- #Shared\n")));
	const FString WithNamed = Read();
	TestFalse(TEXT("Its text runs"), Run(WithNamed).bIsError);
	TestEqual(TEXT("Named reroute after its own script"), Read(), WithNamed);

	TArray<UPCGNode*> Nodes = Graph->GetNodes();
	Nodes.Add(Graph->GetOutputNode());
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		for (int32 Other = Index + 1; Other < Nodes.Num(); ++Other)
		{
			TestFalse(FString::Printf(TEXT("%s and %s do not overlap"), *Nodes[Index]->GetName(), *Nodes[Other]->GetName()),
				FMath::Abs(Nodes[Index]->PositionX - Nodes[Other]->PositionX) < 200 && FMath::Abs(Nodes[Index]->PositionY - Nodes[Other]->PositionY) < 60);
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionSequenceScriptTest, FClarionExtendedTestBase, "ClarionExtended.Sequence.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionSequenceScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/LS_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	ULevelSequence* Sequence = NewObject<ULevelSequence>(CreatePackage(*AssetPath), TEXT("LS_Script"), RF_Public | RF_Standalone | RF_Transactional);
	Sequence->Initialize();
	UMovieScene* Scene = Sequence->GetMovieScene();
	Scene->SetDisplayRate(FFrameRate(30, 1));
	const auto Run = [&](const FString& Script, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(TEXT("level_sequence_apply_delta"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("level_sequence_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	const FString Empty = Read();
	const TCHAR* Script = TEXT(
		"Playback = 0..150\n"
		"Spawnable:PointLight as Lamp\n"
		"  Template.InitialLifeSpan = 5\n"
		"  3DTransformTrack\n"
		"    Section\n"
		"      Location.X = 12.5\n"
		"      Keys.Location.Z = 0: 100 | 30: 200 linear | 45.5: 250 constant | 2s: 0 user 3.5\n"
		"      Infinity.Location.Z = Constant, Cycle\n"
		"  Possessable as LightComponent0\n"
		"    FloatTrack\n"
		"      Property = Intensity\n"
		"      Section\n"
		"        Default = 8.5\n"
		"  Possessable:BoxComponent as Box\n"
		"    ByteTrack\n"
		"      Property = BodyInstance.CollisionEnabled\n"
		"      Section\n"
		"        Default = QueryOnly\n"
		"  BoolTrack\n"
		"    Property = bCanBeDamaged\n"
		"    Section\n"
		"      Range = 10..60\n"
		"      EaseIn = 5\n"
		"      Keys = 10: True | 20..24: False\n"
		"Spawnable:CineCameraActor as Cam\n"
		"CameraCutTrack\n"
		"  Section\n"
		"    CameraBindingID = #Cam\n"
		"EventTrack\n"
		"  DisplayName = \"Doors\"\n"
		"  Section\n"
		"    Keys = 30: OpenDoor | 90: CloseDoor\n");
	const IClaireonTool::FToolResult Dry = Run(Script, /*bDryRun=*/true);
	TestFalse(TEXT("Dry run: ") + Dry.ErrorMessage, Dry.bIsError);
	TestEqual(TEXT("A dry run changes nothing"), Read(), Empty);
	TestNull(TEXT("A dry run makes no Blueprint"), Sequence->GetDirectorBlueprint());
	const TGuardValue<TEnumAsByte<ESaveOnCompile>> SaveOnCompile(GetMutableDefault<UBlueprintEditorSettings>()->SaveOnCompile, SoC_Always);
	const IClaireonTool::FToolResult Made = Run(Script);
	TestFalse(TEXT("Nothing is saved without save"), FPackageName::DoesPackageExist(AssetPath));
	if (!TestFalse(TEXT("Make a sequence: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	TestTrue(TEXT("New events are named: ") + Made.Summary, Made.Summary.Contains(TEXT("OpenDoor, CloseDoor")) && !Made.Summary.Contains(TEXT("NOT")));
	TestEqual(TEXT("Spawnables"), Scene->GetSpawnableCount(), 2);
	const FGuid Lamp = Scene->GetSpawnable(Scene->GetSpawnable(0).GetName() == TEXT("Lamp") ? 0 : 1).GetGuid();
	TestNotNull(TEXT("A spawnable gets a spawn track"), Scene->FindTrack(UMovieSceneSpawnTrack::StaticClass(), Lamp));
	const UMovieSceneTrack* Move = Scene->FindTrack(UMovieScene3DTransformTrack::StaticClass(), Lamp);
	const TArrayView<FMovieSceneDoubleChannel*> Channels = Move ? Move->GetAllSections()[0]->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>() : TArrayView<FMovieSceneDoubleChannel*>();
	if (TestTrue(TEXT("Transform channels"), Channels.Num() == 9))
	{
		TestEqual(TEXT("Value without keys"), Channels[0]->GetDefault().Get(0.0), 12.5);
		TestEqual(TEXT("Keys"), Channels[2]->GetNumKeys(), 4);
		double Value = 0.0;
		Channels[2]->Evaluate(ConvertFrameTime(FFrameTime(37), Scene->GetDisplayRate(), Scene->GetTickResolution()), Value);
		TestTrue(TEXT("Linear between the keys"), Value > 215.0 && Value < 230.0);
	}
	const FString Text = Read();
	for (const TCHAR* Part : { TEXT("Keys.Location.Z = 0: 100 | 30: 200 linear | 45.5: 250 constant | 60: 0 user 3.5\n"), TEXT("Infinity.Location.Z = Constant, Cycle\n"), TEXT("Range = 10..60\n"), TEXT("EaseIn = 5\n"), TEXT("Default = QueryOnly\n"), TEXT("Keys = 10: True | 20..24: False\n"), TEXT("Default = 8.5\n"), TEXT("CameraBindingID = #"), TEXT("Keys = 30: OpenDoor | 90: CloseDoor\n"), TEXT("Template.InitialLifeSpan = 5\n"), TEXT("DisplayName = \"Doors\"\n") })
	{
		TestTrue(FString::Printf(TEXT("Read: %s in %s"), Part, *Text), Text.Contains(Part));
	}
	const IClaireonTool::FToolResult Same = Run(Text);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);
	{
		// The text makes the same in another asset
		const TGuardValue<FString> Path(AssetPath, AssetPath + TEXT("_Paste"));
		Cleanup();
		ULevelSequence* Other = NewObject<ULevelSequence>(CreatePackage(*AssetPath), TEXT("LS_Script_Paste"), RF_Public | RF_Standalone | RF_Transactional);
		Other->Initialize();
		const IClaireonTool::FToolResult Pasted = Run(Text);
		TestFalse(TEXT("Paste into another asset: ") + Pasted.ErrorMessage, Pasted.bIsError);
		// Bindings are sorted by their ids
		TArray<FString> Lines;
		TArray<FString> OtherLines;
		WithoutIds(Text).ParseIntoArrayLines(Lines);
		WithoutIds(Read()).ParseIntoArrayLines(OtherLines);
		Lines.Sort();
		OtherLines.Sort();
		TestEqual(TEXT("Text of the other asset"), FString::Join(OtherLines, TEXT("\n")), FString::Join(Lines, TEXT("\n")));
		Cleanup();
	}

	for (const TCHAR* Wrong : { TEXT("Nope"), TEXT("#Nope\n  Actor = None"), TEXT("#Lamp\n  Nope = 1"), TEXT("#Lamp\n  Template.Nope = 1"), TEXT("#Lamp\n  FloatTrack\n    Section"), TEXT("#Lamp\n  FloatTrack\n    Property = Nope"), TEXT("Section"), TEXT("Spawnable as X"),
		TEXT("CameraCutTrack"), TEXT("Playback = all"), TEXT("Playback = 9..3"), TEXT("Playback = 0..9\nDisplayRate = 24"), TEXT("Possessable as X\n  Actor = NoSuchActor"), TEXT("#Lamp\n  3DTransformTrack\n    Section\n      Keys.Nope = 0: 1"), TEXT("#Lamp\n  3DTransformTrack\n    Section\n      Keys.Location.X = 0: a"),
		TEXT("#Lamp\n  3DTransformTrack\n    Section\n      Keys.Location.X = 1"), TEXT("#Lamp\n  3DTransformTrack\n    Section\n      Keys.Location.X = 0: 1 curvy"), TEXT("EventTrack\n  Section\n    Keys = 0: OpenDoor(Nope=1)") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("Spawnable:PointLight as Extra\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), Text);

	// Single keys and the director Blueprint at the path of the sequence
	const FString Section = FString::Printf(TEXT("#%s\n"), *Text.Mid(Text.Find(TEXT("3DTransformSection #")) + 20, 4));
	const IClaireonTool::FToolResult Edit = Run(Section + TEXT("  Keys.Location.Z += 30: 210 | 70: 5\n  del Keys.Location.Z[45.5]"));
	TestFalse(TEXT("Edit keys: ") + Edit.ErrorMessage, Edit.bIsError);
	TestTrue(TEXT("Edited keys: ") + Read(), Read().Contains(TEXT("Keys.Location.Z = 0: 100 | 30: 210 | 60: 0 user 3.5 | 70: 5\n")));
	const TSharedRef<FJsonObject> FillArgs = MakeShared<FJsonObject>();
	FillArgs->SetStringField(TEXT("asset_path"), AssetPath);
	FillArgs->SetStringField(TEXT("graph_name"), TEXT("Sequencer Events"));
	FillArgs->SetStringField(TEXT("script"), TEXT("p = PrintString\nOpenDoor -> p"));
	FillArgs->SetBoolField(TEXT("compile"), true);
	const IClaireonTool::FToolResult Fill = Call(TEXT("bp_apply_delta"), FillArgs);
	TestTrue(TEXT("Edit the event: ") + Fill.ErrorMessage + Fill.Summary, !Fill.bIsError && Fill.Summary.Contains(TEXT("compiled: 0 error(s)")));
	TestFalse(TEXT("Remove"), Run(TEXT("del #Lamp")).bIsError);

	// An actor of the open level and its component
	UWorld* World = GEditor->GetEditorWorldContext().World();
	FActorSpawnParameters Transient;
	Transient.ObjectFlags = RF_Transient;
	Transient.bTemporaryEditorActor = true;
	AActor* Light = World->SpawnActor<APointLight>(FVector::ZeroVector, FRotator::ZeroRotator, Transient);
	ON_SCOPE_EXIT { World->EditorDestroyActor(Light, false); };
	const IClaireonTool::FToolResult Bound = Run(FString::Printf(TEXT("Possessable as Sun\n  Actor = %s\n  Possessable as LightComponent0\n    FloatTrack\n      Property = Intensity\n      Section\n        Keys = 0: 1"), *Light->GetName()));
	TestFalse(TEXT("Bind an actor: ") + Bound.ErrorMessage, Bound.bIsError);
	TestTrue(TEXT("Bound actor: ") + Read(), Read().Contains(TEXT("Possessable:PointLight as Sun")) && Read().Contains(TEXT(":") + Light->GetName()) && Read().Contains(TEXT("Possessable:PointLightComponent as LightComponent0")));
	TestEqual(TEXT("Spawnables after the removal"), Scene->GetSpawnableCount(), 1);

	const IClaireonTool::FToolResult Sorted = Run(TEXT(
		"Marks = 30: \"Door | open\" | 60 | 90: \"Cut\" fence\n"
		"#Sun\n"
		"  Folder = Lights/Key\n"
		"  ComponentMaterialTrack\n"
		"    Section\n"
		"      Keys.Glow = 0: 1 | 30: 2 linear\n"
		"      Keys.Tint.R = 0: 0.5\n"
		"      Tint.G = 0.25\n"
		"FadeTrack\n"
		"  Folder = Lights\n"));
	TestFalse(TEXT("Folders, marks, material parameters: ") + Sorted.ErrorMessage, Sorted.bIsError);
	const FString InFolders = Read();
	for (const TCHAR* Part : { TEXT("Marks = 30: \"Door | open\" | 60: \"A\" | 90: \"Cut\" fence\n"), TEXT("  Folder = Lights/Key\n"), TEXT("  Folder = Lights\n"), TEXT("Keys.Glow = 0: 1 | 30: 2 linear\n"), TEXT("Keys.Tint.R = 0: 0.5\n"), TEXT("Tint.G = 0.25\n") })
	{
		TestTrue(FString::Printf(TEXT("Read: %s in %s"), Part, *InFolders), InFolders.Contains(Part));
	}
	TestFalse(TEXT("Run its text"), Run(InFolders).bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), InFolders);
	TestEqual(TEXT("Root folders"), Scene->GetNumRootFolders(), 1);
	TestFalse(TEXT("Out of the folder"), Run(TEXT("Marks = None\n#Sun\n  Folder = None")).bIsError);
	TestFalse(TEXT("No folder and marks: ") + Read(), Read().Contains(TEXT("Lights/Key")) || Read().Contains(TEXT("Marks")));
	TestTrue(TEXT("Refused: marks"), Run(TEXT("Marks = door")).bIsError);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionAnimBlueprintScriptTest, FClarionExtendedTestBase, "ClarionExtended.AnimBlueprint.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionAnimBlueprintScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/ABP_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	// The compile collects garbage
	const TStrongObjectPtr<UAnimBlueprintFactory> Factory(NewObject<UAnimBlueprintFactory>());
	Factory->TargetSkeleton = LoadObject<USkeleton>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube_Skeleton.SkeletalCube_Skeleton"));
	UBlueprint* Anim = Cast<UBlueprint>(FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("ABP_Script"), TEXT("/Game/__MCPTests/Auto"), UAnimBlueprint::StaticClass(), Factory.Get()));
	if (!TestNotNull(TEXT("Anim Blueprint"), Anim))
	{
		return false;
	}
	const auto Run = [&](const FString& Script, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		Args->SetBoolField(TEXT("compile"), true);
		return Call(TEXT("animbp_apply_delta"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("animbp_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	const FString Empty = Read();
	const FString Members = TEXT("var Speed float\nvar bHit bool\n");
	const FString Script = Members + TEXT(
		"graph AnimGraph\n"
		"    m = AnimGraphNode_StateMachine\n"
		"      Name = Locomotion\n"
		"    save = AnimGraphNode_SaveCachedPose\n"
		"      CacheName = Base\n"
		"      Pose <- m.Pose\n"
		"    use = AnimGraphNode_UseCachedPose\n"
		"      Cache = Base\n"
		"    b = AnimGraphNode_LayeredBoneBlend\n"
		"      BasePose <- use.Pose\n"
		"      BlendPoses_1 <- i.Pose\n"
		"      BlendWeights_1 <- access(Speed) * 0.5\n"
		"      BlendWeights_0 <- bind(Speed)\n"
		"    i = AnimGraphNode_LocalRefPose\n"
		"    Output <- b.Pose\n"
		"machine Locomotion\n"
		"    Entry -> Idle\n"
		"    Idle -> \"Run Fast\"\n"
		"        CrossfadeDuration = 0.4\n"
		"        SharedCrossfade = Soft\n"
		"        LogicType = TLT_Custom\n"
		"        Rule <- Speed > 10 and not bHit\n"
		"        blend\n"
		"            s = AnimGraphNode_TransitionPoseEvaluator\n"
		"            d = AnimGraphNode_TransitionPoseEvaluator\n"
		"              DataSource = EDS_DestinationPose\n"
		"            two = AnimGraphNode_TwoWayBlend\n"
		"              A <- s.Pose\n"
		"              B <- d.Pose\n"
		"              Alpha = 0.25\n"
		"            Output <- two.Pose\n"
		"    C -> \"Run Fast\"\n"
		"        SharedRules = \"Is Hit\"\n"
		"        SharedCrossfade = Soft\n"
		"    \"Run Fast\" -> Idle\n"
		"        Rule = true\n"
		"    Any -> C\n"
		"        SharedRules = \"Is Hit\"\n"
		"        Rule <- bHit\n"
		"    C -> Idle\n"
		"        Rule = true\n"
		"    state Idle\n"
		"        p = AnimGraphNode_LocalRefPose\n"
		"        Output <- p.Pose\n"
		"    state \"Run Fast\"\n"
		"        bAlwaysResetOnEntry = true\n"
		"        p = AnimGraphNode_IdentityPose\n"
		"        Output <- p.Pose\n"
		"    conduit C\n"
		"        Rule = true\n"
		"    alias Any\n"
		"        States = Idle, \"Run Fast\"\n");
	const IClaireonTool::FToolResult Dry = Run(Script, /*bDryRun=*/true);
	TestFalse(TEXT("Dry run: ") + Dry.ErrorMessage, Dry.bIsError);
	TestEqual(TEXT("A dry run changes nothing"), Read(), Empty);
	TestEqual(TEXT("Nor the variables"), Anim->NewVariables.Num(), 0);
	const IClaireonTool::FToolResult Made = Run(Script);
	if (!TestFalse(TEXT("Make graphs: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	TestTrue(TEXT("Compiles: ") + Made.Summary, Made.Summary.Contains(TEXT("compiled: 0 error(s)")));
	const FString Text = Read();
	for (const TCHAR* Part : { TEXT("BlendWeights_0 <- bind(Speed)\n"), TEXT("BlendWeights_1 <- access(Speed) * 0.5\n"), TEXT("      Cache = Base\n"), TEXT("    Entry -> Idle\n"), TEXT("        Rule <- Speed > 10 and not bHit\n"), TEXT("        blend\n            Output <- "), TEXT("Alpha = 0.25"),
		TEXT("        CrossfadeDuration = 0.4\n"), TEXT("    conduit C\n        Rule = true\n"), TEXT("    state \"Run Fast\"\n        bAlwaysResetOnEntry = True\n        Output <- ") })
	{
		TestTrue(FString::Printf(TEXT("Has '%s': "), Part) + Text, Text.Contains(Part));
	}
	TArray<FString> Parts;
	TestEqual(TEXT("A shared rule stands once: ") + Text, Text.ParseIntoArray(Parts, TEXT("Rule <- bHit\n")), 2);
	TestEqual(TEXT("Both have its name"), Text.ParseIntoArray(Parts, TEXT("SharedRules = \"Is Hit\"\n")), 3);
	TestEqual(TEXT("The blend is shared"), Text.ParseIntoArray(Parts, TEXT("CrossfadeDuration = 0.4\n")), 3);
	TestEqual(TEXT("The blend graph keeps its two poses"), Text.ParseIntoArray(Parts, TEXT("{AnimGraphNode_TransitionPoseEvaluator}")), 3);
	const IClaireonTool::FToolResult Same = Run(Text);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);
	{
		// The text makes the same in another asset
		const TGuardValue<FString> Path(AssetPath, AssetPath + TEXT("_Paste"));
		Cleanup();
		FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("ABP_Script_Paste"), TEXT("/Game/__MCPTests/Auto"), UAnimBlueprint::StaticClass(), Factory.Get());
		const IClaireonTool::FToolResult Pasted = Run(Members + Text);
		TestFalse(TEXT("Paste into another asset: ") + Pasted.ErrorMessage, Pasted.bIsError);
		TestTrue(TEXT("The copy compiles: ") + Pasted.Summary, Pasted.Summary.Contains(TEXT("compiled: 0 error(s)")));
		TestEqual(TEXT("Lines of the other asset"), Read().Len(), Text.Len());
		Cleanup();
	}

	for (const TCHAR* Wrong : { TEXT("nope"), TEXT("machine Nope\n    state A"), TEXT("graph Nope\n    a = AnimGraphNode_LocalRefPose"), TEXT("machine Locomotion\n    Idle -> Nope"), TEXT("machine Locomotion\n    state Idle as C"),
		TEXT("machine Locomotion\n    del Nope"), TEXT("machine Locomotion\n    del Idle -> C"), TEXT("machine Locomotion\n    conduit Idle"), TEXT("machine Locomotion\n    alias Any\n        States = Nope"),
		TEXT("machine Locomotion\n    Idle -> C\n        LogicType = Nope"), TEXT("machine Locomotion\n    Idle -> C\n        Rule <- Nope > 1"),
		TEXT("machine Locomotion\n    Idle -> C\n        SharedNope = A"), TEXT("machine Locomotion\n    Idle -> C\n        blend\n            p = AnimGraphNode_LocalRefPose"),
		TEXT("graph AnimGraph\n    a = AnimGraphNode_SequencePlayer\n      Nope = 1"), TEXT("graph AnimGraph\n    a = AnimGraphNode_SequencePlayer\n      PlayRate <- bind(Nope)"),
		TEXT("graph AnimGraph\n    a = AnimGraphNode_SequencePlayer\n      Sequence <- bind(Speed)"), TEXT("graph AnimGraph\n    a = AnimGraphNode_UseCachedPose\n      Cache = Nope"), TEXT("graph AnimGraph\n    a = AnimGraphNode_StateMachine\n      Name = AnimGraph") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("machine Locomotion\n    state Extra\n")) + Wrong).bIsError);
		TestTrue(FString::Printf(TEXT("Refused alone: %s"), Wrong), Run(Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), Text);

	const IClaireonTool::FToolResult Edited = Run(TEXT("machine Locomotion\n    state \"Run Fast\" as Run\n    Run -> C\n        Rule = true\n    del Any\n    del C -> Idle\n"));
	TestTrue(TEXT("Edit the states: ") + Edited.ErrorMessage + Edited.Summary, !Edited.bIsError && Edited.Summary.Contains(TEXT("compiled: 0 error(s)")));
	const FString After = Read();
	TestTrue(TEXT("The shared rule stays when one of its transitions goes: ") + After, After.Contains(TEXT("        SharedRules = \"Is Hit\"\n        Rule <- bHit\n")));
	TestTrue(TEXT("Renamed with its transitions: ") + After, After.Contains(TEXT("    Idle -> Run\n")) && After.Contains(TEXT("    C -> Run\n")) && After.Contains(TEXT("    Run -> C\n        Rule = true\n")) && !After.Contains(TEXT("Run Fast")));
	TestFalse(TEXT("Removed parts are gone: ") + After, After.Contains(TEXT("Any")) || After.Contains(TEXT("C -> Idle")));
	TestFalse(TEXT("Undo"), !GEditor->UndoTransaction());
	TestEqual(TEXT("Text after undo"), Read(), Text);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionStateTreeScriptTest, FClarionExtendedTestBase, "ClarionExtended.StateTree.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionStateTreeScriptTest::RunTest(const FString& Parameters)
{
	AssetPath = TEXT("/Game/__MCPTests/Auto/ST_Script");
	Cleanup();
	ON_SCOPE_EXIT { Cleanup(); };
	UStateTreeFactory* Factory = NewObject<UStateTreeFactory>();
	Factory->SetSchemaClass(UStateTreeComponentSchema::StaticClass());
	UStateTree* Tree = Cast<UStateTree>(FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("ST_Script"), TEXT("/Game/__MCPTests/Auto"), UStateTree::StaticClass(), Factory));
	UStateTreeEditorData* Data = Tree ? Cast<UStateTreeEditorData>(Tree->EditorData) : nullptr;
	if (!TestNotNull(TEXT("State Tree"), Data))
	{
		return false;
	}
	const auto Run = [&](const FString& Script, bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		Args->SetBoolField(TEXT("compile"), true);
		return Call(TEXT("statetree_apply_delta"), Args);
	};
	const auto Read = [&]
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		const IClaireonTool::FToolResult Result = Call(TEXT("statetree_get_text"), Args);
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	const FString Empty = Read();
	const TCHAR* Script = TEXT(
		"Parameters.Pause:float = 2.5\n"
		"Parameters.Count:int32 = 1\n"
		"Parameters.Spots:Vector[] = ((X=1,Y=2,Z=3))\n"
		"StateTreeDelayTask\n"
		"  bRunForever = true\n"
		"#Root\n"
		"  State as Idle\n"
		"    StateTreeDelayTask as Wait\n"
		"      RandomDeviation = 0.5\n"
		"      Duration <- Parameters.Pause\n"
		"    Transition\n"
		"      State = #Chase\n"
		"      Priority = High\n"
		"      StateTreeCompareFloatCondition\n"
		"        Left <- #Wait.Duration\n"
		"        Right = 7\n"
		"        Operator = Greater\n"
		"  State as Chase\n"
		"    StateTreeCompareIntCondition\n"
		"      bInvert = true\n"
		"      Left <- Parameters.Count\n"
		"      Right = 3\n"
		"    StateTreeDelayTask\n"
		"      bRunForever = true\n"
		"    Transition\n"
		"      Trigger = OnTick\n"
		"      State = #Idle\n");
	const IClaireonTool::FToolResult Dry = Run(Script, /*bDryRun=*/true);
	TestFalse(TEXT("Dry run: ") + Dry.ErrorMessage, Dry.bIsError);
	TestEqual(TEXT("A dry run changes nothing"), Read(), Empty);
	const IClaireonTool::FToolResult Made = Run(Script);
	if (!TestFalse(TEXT("Make a tree: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	TestTrue(TEXT("Compiles: ") + Made.Summary, Made.Summary.Contains(TEXT("\ncompiled")));
	TestTrue(TEXT("Ready to run"), Tree->IsReadyToRun());
	TestEqual(TEXT("Child states"), Data->SubTrees[0]->Children.Num(), 2);
	TestEqual(TEXT("Bindings"), Data->EditorBindings.GetBindings().Num(), 3);
	const FString Text = Read();
	TestTrue(TEXT("Values and bindings are read: ") + Text, Text.Contains(TEXT("Parameters.Pause:float = 2.5\n")) && Text.Contains(TEXT("Duration <- Parameters.Pause\n")) && Text.Contains(TEXT("Priority = High\n")));
	const IClaireonTool::FToolResult Same = Run(Text);
	TestFalse(TEXT("The text is a valid script: ") + Same.ErrorMessage, Same.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), Text);
	{
		// The text makes the same in another asset
		const TGuardValue<FString> Path(AssetPath, AssetPath + TEXT("_Paste"));
		Cleanup();
		FAssetToolsModule::GetModule().Get().CreateAsset(TEXT("ST_Script_Paste"), TEXT("/Game/__MCPTests/Auto"), UStateTree::StaticClass(), Factory);
		const IClaireonTool::FToolResult Pasted = Run(Text);
		TestFalse(TEXT("Paste into another asset: ") + Pasted.ErrorMessage, Pasted.bIsError);
		TestEqual(TEXT("Text of the other asset"), WithoutIds(Read()), WithoutIds(Text));
		Cleanup();
	}

	for (const TCHAR* Wrong : { TEXT("Nope"), TEXT("#Nope\n  Weight = 1"), TEXT("#Idle\n  Nope = 1"), TEXT("#Idle\n  Type = Nope"), TEXT("StateTreeCompareIntCondition"), TEXT("Transition"), TEXT("#Idle\n  Transition\n    State = #Nope"),
		TEXT("#Idle\n  Transition\n    State = Nope"), TEXT("#Root under"), TEXT("#Chase\n  #Root"), TEXT("Parameters.New = 1"), TEXT("Parameters.New:Nope = 1"), TEXT("#Idle\n  StateTreeDelayTask\n    Duration <- Parameters.Nope"),
		TEXT("#Idle\n  StateTreeDelayTask\n    Duration <- Parameters.Spots"), TEXT("#Idle\n  StateTreeDelayTask\n    Nope <- Parameters.Pause"), TEXT("#Idle\n  StateTreeDelayTask at 0 as First\n    Duration <- #Wait.Duration") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("State as Extra\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("Text after mistakes"), Read(), Text);

	const IClaireonTool::FToolResult Moved = Run(TEXT("#Root\n  #Chase at 0\n#Idle as Rest"));
	TestFalse(TEXT("Move and rename: ") + Moved.ErrorMessage, Moved.bIsError);
	TestEqual(TEXT("Moved state"), Data->SubTrees[0]->Children[0]->Name, FName(TEXT("Chase")));
	TestEqual(TEXT("New name in the link"), Data->SubTrees[0]->Children[0]->Transitions[0].State.Name, FName(TEXT("Rest")));

	const IClaireonTool::FToolResult Linked = Run(TEXT("State as Shared\n  Type = Subtree\n  Parameters.Speed:double = 4\n  StateTreeDelayTask\n#Root\n  State as Use\n    Type = Linked\n    LinkedSubtree = #Shared\n    Parameters.Speed = 9"));
	TestFalse(TEXT("Linked state: ") + Linked.ErrorMessage, Linked.bIsError);
	const FString WithLink = Read();
	TestTrue(TEXT("Own value of a linked state: ") + WithLink, WithLink.Contains(TEXT("Parameters.Speed:double = 9\n")) && WithLink.Contains(TEXT("Parameters.Speed:double = 4\n")));
	TestFalse(TEXT("Remove"), Run(TEXT("del #Use\ndel #Shared\ndel Parameters.Spots")).bIsError);
	TestFalse(TEXT("Removed parts are gone"), Read().Contains(TEXT("Speed")) || Read().Contains(TEXT("Spots")));

	const IClaireonTool::FToolResult Computed = Run(FString::Printf(TEXT("#Rest\n  StateTreeDelayTask as Late\n    Duration <- AddFloat(Left=Parameters.Pause, Right=MultiplyFloat(Left=#%s.Duration, Right=2))"), *Text.Mid(Text.Find(TEXT("Left <- #")) + 9, 4)));
	TestTrue(TEXT("Property function: ") + Computed.ErrorMessage + Computed.Summary, !Computed.bIsError && Computed.Summary.Contains(TEXT("\ncompiled")));
	const FString WithFunction = Read();
	TestTrue(TEXT("The function is read: ") + WithFunction, WithFunction.Contains(TEXT("Duration <- AddFloat(Left=Parameters.Pause, Right=MultiplyFloat(Left=#")) && WithFunction.Contains(TEXT(".Duration, Right=2")));
	const IClaireonTool::FToolResult ComputedAgain = Run(WithFunction);
	TestFalse(TEXT("Run its text: ") + ComputedAgain.ErrorMessage, ComputedAgain.bIsError);
	TestEqual(TEXT("Text after its own script"), Read(), WithFunction);
	for (const TCHAR* Wrong : { TEXT("Nope(Left=1)"), TEXT("AddFloat(Nope=1)"), TEXT("AddFloat(Left=door)"), TEXT("AddFloat(Left=Parameters.Nope)"), TEXT("AddFloat(Left=#Late.Duration)") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("#Rest\n  StateTreeDelayTask at 0\n    Duration <- ")) + Wrong).bIsError);
	}
	TestTrue(TEXT("Refused: not an output"), Run(TEXT("#Rest\n  StateTreeDelayTask\n    Duration -> Parameters.Pause")).bIsError);
	TestEqual(TEXT("Text after mistakes"), Read(), WithFunction);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionCurveScriptTest, FClarionExtendedTestBase, "ClarionExtended.Curve.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionCurveScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("uobject_apply_script");
	const TCHAR* Get = TEXT("uobject_get_text");
	UCurveFloat* Curve = MakeAsset<UCurveFloat>(TEXT("/Game/__MCPTests/Auto/C_Script"));
	const FString Text = TEXT("Keys = -1: 0 user 2 | 0: 1 linear | 0: 2 constant | 1.5: 3 | 2: 4 break 1 -1.5 weight both 0.25 0.5 | 3: 0.001\nDefault = 7\nInfinity = Constant, CycleWithOffset\n");
	const IClaireonTool::FToolResult Made = RunScript(Apply, Text);
	TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError);
	TestEqual(TEXT("Text of the curve"), ReadScript(Get), Text);
	TestEqual(TEXT("Halfway of a linear part"), Curve->GetFloatValue(1.0f), 2.0f);
	TestFalse(TEXT("Edit"), RunScript(Apply, TEXT("Keys += 1.5: 5 linear | 4: 9\ndel Keys[-1]\nInfinity = Constant, Constant\nDefault = None\n")).bIsError);
	const FString Edited = TEXT("Keys = 0: 1 linear | 0: 2 constant | 1.5: 5 linear | 2: 4 break 1 -1.5 weight both 0.25 0.5 | 3: 0.001 | 4: 9\n");
	TestEqual(TEXT("After the edit"), ReadScript(Get), Edited);
	for (const TCHAR* Wrong : { TEXT("Keys = 1"), TEXT("Keys = 0: big"), TEXT("Keys = 0: 1 | 1: 2 wavy"), TEXT("Keys.R = 0: 1"), TEXT("del Keys[77]"), TEXT("del Keys"), TEXT("Infinity = Never"), TEXT("Default = x") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), RunScript(Apply, FString(TEXT("Keys = 0: 0\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("After mistakes"), ReadScript(Get), Edited);
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo"), ReadScript(Get), Text);
	Cleanup();

	MakeAsset<UCurveLinearColor>(TEXT("/Game/__MCPTests/Auto/C_Color"));
	const FString Color = TEXT("AdjustHue = 20\nKeys.R = 0: 1 linear | 1: 0 linear\nKeys.G = \nKeys.B = 0: 0.5 linear\nKeys.A = 0: 1 constant\n");
	TestFalse(TEXT("Color"), RunScript(Apply, Color).bIsError);
	TestEqual(TEXT("Text of the color"), ReadScript(Get), Color);
	Cleanup();

	const UCurveTable* Table = MakeAsset<UCurveTable>(TEXT("/Game/__MCPTests/Auto/CT_Script"));
	const FString Rows = TEXT("Keys.Rifle.Damage = 0: 10 | 100: 5 linear\nKeys.Pistol = 0: 1 constant\n");
	TestFalse(TEXT("Rows"), RunScript(Apply, Rows).bIsError);
	TestEqual(TEXT("Text of the rows"), ReadScript(Get), Rows);
	TestFalse(TEXT("Remove a row"), RunScript(Apply, TEXT("del Keys.Pistol\nKeys.Rifle.Damage += 50: 8\n")).bIsError);
	TestEqual(TEXT("One row"), ReadScript(Get), TEXT("Keys.Rifle.Damage = 0: 10 | 50: 8 | 100: 5 linear\n"));
	TestEqual(TEXT("Rows of the table"), Table->GetRowMap().Num(), 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionBlendSpaceScriptTest, FClarionExtendedTestBase, "ClarionExtended.BlendSpace.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionBlendSpaceScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("uobject_apply_script");
	const TCHAR* Get = TEXT("uobject_get_text");
	const FString Folder = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/");
	const auto Make = [&]()
	{
		AssetPath = TEXT("/Game/__MCPTests/Auto/BS_Script");
		Cleanup();
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), AssetPath);
		Args->SetStringField(TEXT("asset_class"), TEXT("BlendSpace"));
		TestTrue(TEXT("A blend space needs a skeleton"), Call(TEXT("asset_create"), Args).bIsError);
		Args->SetStringField(TEXT("skeleton"), Folder + TEXT("TutorialTPP_Skeleton"));
		const IClaireonTool::FToolResult Result = Call(TEXT("asset_create"), Args);
		return TestFalse(TEXT("Create: ") + Result.ErrorMessage, Result.bIsError);
	};
	if (!Make())
	{
		return false;
	}
	const UBlendSpace* Space = FindObject<UBlendSpace>(nullptr, TEXT("/Game/__MCPTests/Auto/BS_Script.BS_Script"));
	const FString Idle = Folder + TEXT("Tutorial_Idle.Tutorial_Idle");
	const FString Walk = Folder + TEXT("Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");
	const IClaireonTool::FToolResult Made = RunScript(Apply, FString::Printf(TEXT(
		"BlendParameters[0] = (DisplayName=\"Side\",Min=-100,Max=100,GridNum=4)\n"
		"BlendParameters[1].DisplayName = Speed\n"
		"BlendParameters[1].Max = 300\n"
		"InterpolationParam[1].InterpolationTime = 0.2\n"
		"SampleData += (Animation=%s)\n"
		"SampleData += (Animation=%s,SampleValue=(X=0,Y=300),RateScale=1.5)\n"
		"SampleData += (Animation=%s,SampleValue=(X=100,Y=300))\n"), *Idle, *Walk, *Walk));
	TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError);
	const FString Text = ReadScript(Get);
	TestTrue(TEXT("Both axes: ") + Text, Text.Contains(TEXT("BlendParameters[0] = (DisplayName=\"Side\",Min=-100")) && Text.Contains(TEXT("BlendParameters[1] = (DisplayName=\"Speed\",Max=300")) && Text.Contains(TEXT("InterpolationParam[1] = ")));
	TestTrue(TEXT("Values of the axes"), Space && Space->GetBlendParameter(1).Max == 300.0f && Space->GetBlendParameter(0).GridNum == 4);
	TArray<FBlendSampleData> Samples;
	int32 Triangle = INDEX_NONE;
	TestTrue(TEXT("It blends"), Space && Space->GetSamplesFromBlendInput(FVector(0, 150, 0), Samples, Triangle, true) && Samples.Num() == 2);
	for (const FString& Wrong : { FString(TEXT("BlendParameters[3].Max = 1")), FString(TEXT("BlendParameters[x].Max = 1")), FString::Printf(TEXT("SampleData += (Animation=%s)"), *Walk) })
	{
		TestTrue(TEXT("Refused: ") + Wrong, RunScript(Apply, TEXT("bLoop = False\n") + Wrong).bIsError);
	}
	TestEqual(TEXT("After mistakes"), ReadScript(Get), Text);
	TestFalse(TEXT("Remove a sample"), RunScript(Apply, TEXT("del SampleData[1]\n")).bIsError);
	TestEqual(TEXT("Two samples"), Space->GetBlendSamples().Num(), 2);
	Make();
	TestFalse(TEXT("Paste"), RunScript(Apply, Text).bIsError);
	TestEqual(TEXT("Pasted blend space"), ReadScript(Get), Text);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionChooserScriptTest, FClarionExtendedTestBase, "ClarionExtended.Chooser.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionChooserScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("uobject_apply_script");
	const TCHAR* Get = TEXT("uobject_get_text");
	UChooserTable* Chooser = MakeAsset<UChooserTable>(TEXT("/Game/__MCPTests/Auto/CHT_Script"));
	const FString Text = TEXT(
		"OutputObjectType = /Script/Engine.StaticMesh\n"
		"ContextData = (/Script/Chooser.ContextObjectTypeClass(Class=\"/Script/CoreUObject.Class'/Script/Engine.Character'\",Direction=ReadWrite))\n"
		"column MaxWalkSpeed = FloatRange <- CharacterMovement.MaxWalkSpeed\n"
		"  Default = any\n"
		"column bIsCrouched = Bool <- bIsCrouched\n"
		"column MovementMode = Enum <- CharacterMovement.MovementMode\n"
		"  Default = any\n"
		"column MovementMode_2 = MultiEnum <- CharacterMovement.MovementMode\n"
		"column Controller = ObjectClass <- Controller\n"
		"  Default = any\n"
		"column CrouchedEyeHeight = OutputFloat <- CrouchedEyeHeight\n"
		"column BaseTranslationOffset = OutputStruct <- BaseTranslationOffset\n"
		"column Randomize = Randomize\n"
		"row 0 = /Engine/BasicShapes/Cube.Cube\n"
		"  MaxWalkSpeed = 0..100\n"
		"  bIsCrouched = true\n"
		"  MovementMode = MOVE_Walking\n"
		"  CrouchedEyeHeight = 12.5\n"
		"  Randomize = 3\n"
		"row 1 = soft /Engine/BasicShapes/Sphere.Sphere, disabled\n"
		"  MaxWalkSpeed = 100..\n"
		"  MovementMode = not MOVE_Falling\n"
		"  MovementMode_2 = MOVE_Walking | MOVE_Swimming\n"
		"  Controller = SubClassOf /Script/Engine.PlayerController\n"
		"  BaseTranslationOffset = (X=1.000000,Y=2.000000,Z=3.000000)\n"
		"row 2 = table Inner\n"
		"fallback = /Engine/BasicShapes/Cone.Cone\n"
		"  CrouchedEyeHeight = 4\n"
		"table Inner\n"
		"column bIsCrouched = Bool <- bIsCrouched\n"
		"row 0 = /Engine/BasicShapes/Plane.Plane\n"
		"  bIsCrouched = false\n");
	const IClaireonTool::FToolResult Made = RunScript(Apply, Text);
	if (!TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	TestEqual(TEXT("Text of the chooser"), ReadScript(Get), Text);

	// What the engine picks with it, without the column that makes it random
	TestFalse(TEXT("Remove the random column"), RunScript(Apply, TEXT("del column Randomize\n")).bIsError);
	ACharacter* Character = NewObject<ACharacter>(GetTransientPackage());
	const auto Pick = [Chooser, Character](float Speed, bool bCrouched) -> FString
	{
		Character->GetCharacterMovement()->MaxWalkSpeed = Speed;
		Character->GetCharacterMovement()->MovementMode = MOVE_Walking;
		Character->SetIsCrouched(bCrouched);
		FChooserEvaluationContext Context(Character);
		UObject* Found = nullptr;
		UChooserTable::EvaluateChooser(Context, Chooser, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda([&Found](UObject* Result)
		{
			Found = Result;
			return FObjectChooserBase::EIteratorStatus::Stop;
		}));
		return GetNameSafe(Found);
	};
	TestEqual(TEXT("Slow and low"), Pick(50.0f, true), TEXT("Cube"));
	TestEqual(TEXT("The row wrote its output"), Character->CrouchedEyeHeight, 12.5f);
	TestEqual(TEXT("A disabled row is no choice, the nested table is"), Pick(500.0f, false), TEXT("Plane"));

	const IClaireonTool::FToolResult Edited = RunScript(Apply, TEXT(
		"row 1 = /Engine/BasicShapes/Sphere\n"
		"row 1 at 0\n"
		"  MaxWalkSpeed = any\n"
		"row = /Engine/BasicShapes/Cylinder\n"
		"  bIsCrouched = false\n"
		"row at 2 = None\n"
		"del row 0\n"
		"del column MovementMode_2\n"
		"column MaxWalkSpeed\n"
		"  bWrapInput = True\n"));
	TestFalse(TEXT("Edit: ") + Edited.ErrorMessage, Edited.bIsError);
	const FString After = ReadScript(Get);
	TestTrue(TEXT("Order of the rows: ") + After, After.Contains(TEXT("  bWrapInput = True\n")) && After.Contains(TEXT("row 0 = /Engine/BasicShapes/Sphere.Sphere\n  MovementMode = not")) && After.Contains(TEXT("row 1 = None\nrow 2 = table Inner\nrow 3 = /Engine/BasicShapes/Cylinder.Cylinder\n  bIsCrouched = false\n")));
	TestTrue(TEXT("Columns: ") + After, !After.Contains(TEXT("MultiEnum")) && After.Contains(TEXT("BaseTranslationOffset = (X=1.000000")));

	for (const TCHAR* Wrong : { TEXT("row 9 = None"), TEXT("row = /Engine/BasicShapes/Nope"), TEXT("row = /Engine/EngineMaterials/DefaultMaterial"), TEXT("row 0\n  Nope = 1"), TEXT("row 0\n  MaxWalkSpeed = fast"),
		TEXT("row 0\n  MovementMode = MOVE_Nope"), TEXT("column New = Nope <- Controller"), TEXT("column New = Bool <- Controller"), TEXT("column New = Bool <- Nope"), TEXT("column New = Bool <- 3:bIsCrouched"), TEXT("del column Nope"),
		TEXT("del row 9"), TEXT("del table Inner"), TEXT("fallback = None\n  MaxWalkSpeed = 1..2"), TEXT("column MaxWalkSpeed\n  Nope = 1"), TEXT("row 0\n  bIsCrouched = maybe") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), RunScript(Apply, FString(TEXT("row = None\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("After mistakes"), ReadScript(Get), After);
	TestFalse(TEXT("Remove the nested table"), RunScript(Apply, TEXT("del row 2\ndel table Inner\n")).bIsError);
	TestTrue(TEXT("No nested table"), !ReadScript(Get).Contains(TEXT("Inner")));
	Cleanup();

	// A proxy table takes plain values, its runtime data has to follow
	const UProxyAsset* Proxy = MakeAsset<UProxyAsset>(TEXT("/Game/__MCPTests/Auto/PA_Script"));
	const UProxyTable* Table = MakeAsset<UProxyTable>(TEXT("/Game/__MCPTests/Auto/PT_Script"));
	const IClaireonTool::FToolResult Entry = RunScript(Apply, TEXT(
		"Entries[0].Proxy = /Game/__MCPTests/Auto/PA_Script.PA_Script\n"
		"Entries[0].ValueStruct = /Script/Chooser.AssetChooser(Asset=/Engine/BasicShapes/Cube.Cube)\n"));
	TestFalse(TEXT("Entry: ") + Entry.ErrorMessage, Entry.bIsError);
	TestTrue(TEXT("Runtime data of the proxy table"), Table->RuntimeValues.Num() == 1 && Table->RuntimeValues[0].ProxyAsset == Proxy && Table->Keys.Num() == 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionSkeletonScriptTest, FClarionExtendedTestBase, "ClarionExtended.Skeleton.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionSkeletonScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("uobject_apply_script");
	const TCHAR* Get = TEXT("uobject_get_text");
	const USkeleton* Source = LoadObject<USkeleton>(nullptr, TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP_Skeleton.TutorialTPP_Skeleton"));
	if (!TestNotNull(TEXT("Engine skeleton"), Source))
	{
		return false;
	}
	AssetPath = TEXT("/Game/__MCPTests/Auto/SKEL_Script");
	Cleanup();
	USkeleton* Skeleton = DuplicateObject<USkeleton>(Source, CreatePackage(*AssetPath), TEXT("SKEL_Script"));
	Skeleton->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	const FString Before = ReadScript(Get);
	const FString Script = TEXT(
		"retarget pelvis = Skeleton children\n"
		"retarget thigh_l = AnimationScaled\n"
		"virtual bone VB hand = hand_r -> hand_l\n"
		"slot Upper = Body\n"
		"slot group Spare\n"
		"notify Step, Land\n"
		"curve Smile, Frown = morph, material\n"
		"curve Jaw = lod 2, bone head\n"
		"socket Grip = hand_r\n"
		"    RelativeLocation = (X=1,Y=2,Z=3)\n"
		"profile Fast = WeightFactor\n"
		"    spine_01 = 0.5 children\n"
		"    head = 2\n"
		"profile UpperMask = BlendMask\n"
		"    spine_02 = 1 children\n");
	TestFalse(TEXT("Dry run"), RunScript(Apply, Script, true).bIsError);
	TestEqual(TEXT("Dry run changed nothing"), ReadScript(Get), Before);
	const IClaireonTool::FToolResult Made = RunScript(Apply, Script);
	TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError);
	const FString Text = ReadScript(Get);
	const USkeletalMeshSocket* Socket = Skeleton->FindSocket(TEXT("Grip"));
	TestTrue(TEXT("Socket"), Socket && Socket->BoneName == TEXT("hand_r") && Socket->RelativeLocation == FVector(1, 2, 3));
	TestTrue(TEXT("Virtual bone"), Skeleton->GetReferenceSkeleton().FindBoneIndex(TEXT("VB hand")) != INDEX_NONE);
	TestTrue(TEXT("Retargeting"), Skeleton->GetBoneTranslationRetargetingMode(Skeleton->GetReferenceSkeleton().FindBoneIndex(TEXT("thigh_l"))) == EBoneTranslationRetargetingMode::AnimationScaled);
	const UBlendProfile* Mask = Skeleton->GetBlendProfile(TEXT("UpperMask"));
	TestTrue(TEXT("Mask takes the children"), Mask && Mask->GetBoneBlendScale(TEXT("hand_r")) == 1.0f && Mask->GetBoneBlendScale(TEXT("pelvis")) == 0.0f);
	for (const TCHAR* Line : { TEXT("curve Frown, Smile = "), TEXT("curve Jaw = "), TEXT("notify Step, Land"), TEXT("slot Upper = Body"), TEXT("slot group Spare"), TEXT("virtual bone VB hand = hand_r -> hand_l"), TEXT("    spine_02 = 1 children") })
	{
		TestTrue(FString::Printf(TEXT("Text has: %s"), Line), Text.Contains(Line));
	}
	for (const TCHAR* Wrong : { TEXT("socket A = NoBone"), TEXT("virtual bone VB x = hand_r -> NoBone"), TEXT("del curve Nope"), TEXT("rename socket Nope = A"), TEXT("profile P = Wavy"), TEXT("retarget pelvis = Nope"), TEXT("what is this") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), RunScript(Apply, FString(TEXT("notify Extra\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("After mistakes"), ReadScript(Get), Text);
	TestFalse(TEXT("Edit"), RunScript(Apply, TEXT("rename socket Grip = Hold\ndel profile Fast\ndel curve Smile, Frown\ndel virtual bone VB hand\n")).bIsError);
	const FString Edited = ReadScript(Get);
	TestTrue(TEXT("Renamed and deleted"), Edited.Contains(TEXT("socket Hold = hand_r")) && !Edited.Contains(TEXT("Smile")) && !Edited.Contains(TEXT("profile Fast")) && !Edited.Contains(TEXT("VB hand")));
	TestTrue(TEXT("The mask outlives another profile"), Edited.Contains(TEXT("profile UpperMask = BlendMask\n    spine_02 = 1 children")));
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo"), ReadScript(Get), Text);
	return true;
}

#if WITH_GAMEPLAY_CAMERAS
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionCameraScriptTest, FClarionExtendedTestBase, "ClarionExtended.Camera.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionCameraScriptTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	const TCHAR* Apply = TEXT("uobject_apply_script");
	const TCHAR* Get = TEXT("uobject_get_text");
	const UCameraRigAsset* Rig = MakeAsset<UCameraRigAsset>(TEXT("/Game/__MCPTests/Auto/CR_Script"));
	const auto CountNodes = [Rig]()
	{
		const FArrayProperty* Nodes = FindFProperty<FArrayProperty>(Rig->GetClass(), TEXT("AllNodeTreeObjects"));
		return FScriptArrayHelper(Nodes, Nodes->ContainerPtrToValuePtr<void>(Rig)).Num();
	};
	const FString Text = TEXT(
		"RootNode = ArrayCameraNode\n"
		"RootNode.Children[0] = AttachToPlayerPawnCameraNode\n"
		"RootNode.Children[1] = BoomArmCameraNode\n"
		"RootNode.Children[1].BoomOffset = (X=-300,Y=40,Z=60)\n"
		"RootNode.Children[2] = FieldOfViewCameraNode\n"
		"RootNode.Children[2].FieldOfView = 75\n"
		"EnterTransitions[0] = CameraRigTransition\n"
		"EnterTransitions[0].Blend = SmoothBlendCameraNode\n"
		"EnterTransitions[0].Blend.BlendTime = 0.7\n"
		"InitialOrientation = ContextYawPitch\n"
		"param Boom = RootNode.Children[1].BoomOffset preblended\n"
		"param Fov = RootNode.Children[2].FieldOfView\n");
	const IClaireonTool::FToolResult Made = RunScript(Apply, Text);
	TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError);
	TestEqual(TEXT("Text of the rig"), ReadScript(Get), Text);
	TestTrue(TEXT("The rig builds: ") + Made.Summary, Rig->BuildStatus == ECameraBuildStatus::Clean);
	TestEqual(TEXT("Nodes of the graph"), CountNodes(), 4);
	for (const TCHAR* Wrong : { TEXT("RootNode.Children[9] = BoomArmCameraNode"), TEXT("RootNode.Children += NoSuchNode"), TEXT("param X = RootNode.Nope"), TEXT("move RootNode.Children[7] to 1"), TEXT("del param Nope") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), RunScript(Apply, FString(TEXT("RootNode.Children[2].FieldOfView = 10\n")) + Wrong).bIsError);
	}
	TestEqual(TEXT("After mistakes"), ReadScript(Get), Text);
	TestFalse(TEXT("Edit"), RunScript(Apply, TEXT("move RootNode.Children[2] to 0\ndel RootNode.Children[1]\ndel param Boom\n")).bIsError);
	const FString Edited = ReadScript(Get);
	TestTrue(TEXT("The parameter follows its node: ") + Edited, Edited.Contains(TEXT("RootNode.Children[0].FieldOfView = 75")) && Edited.Contains(TEXT("param Fov = RootNode.Children[0].FieldOfView")) && !Edited.Contains(TEXT("Boom = ")));
	TestEqual(TEXT("A deleted node leaves the graph"), CountNodes(), 3);
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo"), ReadScript(Get), Text);
	return true;
}
#endif

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionLandscapeScriptTest, FClarionExtendedTestBase, "ClarionExtended.Landscape.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionLandscapeScriptTest::RunTest(const FString& Parameters)
{
	// The level that is open stays as it is, the tools get another world
	FWorldContext& Context = GEditor->GetEditorWorldContext();
	UWorld* const OpenWorld = Context.World();
	UWorld* const World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("ClarionLandscape"));
	Context.SetCurrentWorld(World);
	GWorld = World;
	const FGuid Before = GEditor->Trans->GetUndoContext(false).TransactionId;
	ON_SCOPE_EXIT
	{
		// No undo step may keep something of that world
		for (int32 Step = 0; Step < 20 && GEditor->Trans->GetUndoContext(false).TransactionId != Before; ++Step)
		{
			GEditor->UndoTransaction(false);
		}
		Context.SetCurrentWorld(OpenWorld);
		GWorld = OpenWorld;
		World->DestroyWorld(false);
	};
	const auto Run = [this](const FString& Script, const bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(TEXT("landscape_apply_script"), Args);
	};
	const auto Read = [this]()
	{
		const IClaireonTool::FToolResult Result = Call(TEXT("landscape_get_text"), MakeShared<FJsonObject>());
		return Result.bIsError ? Result.ErrorMessage : Result.Data->GetStringField(TEXT("text"));
	};
	TestTrue(TEXT("No landscape yet"), Run(TEXT("raise all by 5")).bIsError);
	const IClaireonTool::FToolResult Made = Run(TEXT("create Ground size 127 at (0, 0, 100)"));
	TActorIterator<ALandscape> Found(World);
	if (!TestFalse(TEXT("Create: ") + Made.ErrorMessage, Made.bIsError) || !TestTrue(TEXT("Landscape"), static_cast<bool>(Found)))
	{
		return false;
	}
	ALandscape* Landscape = *Found;
	const auto Height = [Landscape](const double X, const double Y)
	{
		return FMath::RoundToInt(Landscape->GetHeightAtLocation(FVector(X, Y, 0.0), EHeightfieldSource::Editor).Get(-99999.0f));
	};
	TestEqual(TEXT("Height of a new one"), Height(0, 0), 100);
	TestFalse(TEXT("Raise"), Run(TEXT("raise (1000, 0) radius 1000 by 500")).bIsError);
	TestTrue(TEXT("The brush fades out"), Height(1000, 0) == 600 && Height(1700, 0) > 200 && Height(1700, 0) < 580 && Height(2100, 0) == 100);
	TestFalse(TEXT("Flatten"), Run(TEXT("flatten (-2000, 0) radius 800 to 350 falloff 0\nlower (-2000, 0) radius 300 by 50 falloff 0")).bIsError);
	TestTrue(TEXT("World heights"), Height(-2000, 0) == 300 && Height(-2600, 0) == 350 && Height(-2900, 0) == 100);

	const IClaireonTool::FToolResult Layers = Run(TEXT("edit layer Extra\nraise (1000, 0) radius 500 by 100\nflatten (3000, 3000) radius 500 to 250 falloff 0"));
	TestFalse(TEXT("Second edit layer: ") + Layers.ErrorMessage, Layers.bIsError);
	TestTrue(TEXT("Both layers count"), Height(1000, 0) == 700 && Height(3000, 3000) == 250);
	TestFalse(TEXT("Remove the edit layer"), Run(TEXT("del edit layer Extra")).bIsError);
	TestTrue(TEXT("The first layer stays"), Height(1000, 0) == 600 && Height(3000, 3000) == 100);

	const IClaireonTool::FToolResult Road = Run(TEXT("point 0 = (-5000, -4000)\npoint 1 = (0, -4500, 400)\n    Width = 600\npoint 2 = (5000, -4000)\nsegment 0 = 0 -> 1\nsegment 1 = 1 -> 2\napply splines"));
	TestFalse(TEXT("Road: ") + Road.ErrorMessage, Road.bIsError);
	TestTrue(TEXT("The road has no slot at its point"), FMath::Abs(Height(0, -4500) - 400) <= 2 && FMath::Abs(Height(-100, -4500) - 400) <= 5 && FMath::Abs(Height(100, -4500) - 400) <= 5);
	const FString Text = Read();
	TestTrue(TEXT("Text of the road: ") + Text, Text.Contains(TEXT("    Width = 600\n")) && Text.Contains(TEXT("segment 1 = 1 -> 2\n")));

	for (const TCHAR* Wrong : { TEXT("bogus"), TEXT("raise (90000, 0) radius 5 by 1"), TEXT("raise (0, 0) radius 500"), TEXT("lower all by 5 foo 3"), TEXT("paint Nope all"), TEXT("del point 9"), TEXT("segment = 0 -> 1"), TEXT("layer A"),
		TEXT("import height \"C:/no such file.png\""), TEXT("hole (0, 0) radius 300"), TEXT("NoProperty = 3") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(FString(TEXT("raise (1000, 0) radius 500 by 100\npoint = (0, 0)\n")) + Wrong).bIsError);
		TestEqual(FString::Printf(TEXT("Taken back: %s"), Wrong), Height(1000, 0), 600);
	}
	TestFalse(TEXT("Dry run"), Run(TEXT("raise all by 50\ndel point 1"), true).bIsError);
	TestTrue(TEXT("Dry run changed nothing"), Read() == Text && Height(1000, 0) == 600);
	TestFalse(TEXT("Remove a point"), Run(TEXT("del point 1")).bIsError);
	TestTrue(TEXT("Its segments go too"), !Read().Contains(TEXT("segment")));
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo"), Read(), Text);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionTextureScriptTest, FClarionExtendedTestBase, "ClarionExtended.Texture.Script",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionTextureScriptTest::RunTest(const FString& Parameters)
{
	const FString Folder = TEXT("/Game/__MCPTests/Auto/");
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("ClarionTexture.png"));
	const auto CleanAll = [&]
	{
		for (const TCHAR* Name : { TEXT("T_Auto_D"), TEXT("T_Auto_N"), TEXT("T_Auto_ORM"), TEXT("T_Auto_H"), TEXT("T_Auto_Tile"), TEXT("T_Auto_Book"), TEXT("T_Auto_Icon") })
		{
			AssetPath = Folder + Name;
			Cleanup();
		}
		IFileManager::Get().Delete(*File);
	};
	CleanAll();
	ON_SCOPE_EXIT { CleanAll(); };
	const auto Run = [&](const FString& Script, const bool bDryRun = false)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("script"), Script);
		Args->SetBoolField(TEXT("dry_run"), bDryRun);
		return Call(TEXT("texture_apply_script"), Args);
	};
	const auto Find = [&](const TCHAR* Name) { return FindObject<UTexture2D>(nullptr, *(Folder + Name + TEXT(".") + Name)); };
	const auto Pixels = [&](const TCHAR* Name)
	{
		FImage Image;
		UTexture2D* Texture = Find(Name);
		if (TestNotNull(Name, Texture) && FImageUtils::GetTexture2DSourceImage(Texture, Image))
		{
			Image.ChangeFormat(ERawImageFormat::BGRA8, Image.GammaSpace);
		}
		return Image;
	};

	const FString Walls = FString::Printf(TEXT(
		"size 128\n"
		"# a wall\n"
		"stone = bricks(4, 8) * (0.7 + 0.3 * brick_id(4, 8))\n"
		"height = stone * 0.8 + noise(8, 4) * 0.2\n"
		"%sT_Auto_D = ramp(height, #1c1a18, 0.3, #5c5248, #a09078)\n"
		"%sT_Auto_N = normal(height, 2)\n"
		"%sT_Auto_ORM = rgb(ao(height), 0.95 - 0.3 * height, 0)\n"
		"%sT_Auto_H = height\n"), *Folder, *Folder, *Folder, *Folder);
	TestFalse(TEXT("Dry run"), Run(Walls, /*bDryRun=*/true).bIsError);
	TestNull(TEXT("A dry run makes nothing"), Find(TEXT("T_Auto_D")));
	const IClaireonTool::FToolResult Made = Run(Walls);
	if (!TestFalse(TEXT("Script: ") + Made.ErrorMessage, Made.bIsError))
	{
		return false;
	}
	const UTexture2D* Color = Find(TEXT("T_Auto_D"));
	const UTexture2D* Normal = Find(TEXT("T_Auto_N"));
	const UTexture2D* Mask = Find(TEXT("T_Auto_ORM"));
	const UTexture2D* Height = Find(TEXT("T_Auto_H"));
	if (!TestTrue(TEXT("Four textures"), Color && Normal && Mask && Height))
	{
		return false;
	}
	TestTrue(TEXT("Color settings"), Color->SRGB && Color->CompressionSettings == TC_Default && Color->Source.GetSizeX() == 128);
	TestTrue(TEXT("Normal settings"), !Normal->SRGB && Normal->CompressionSettings == TC_Normalmap);
	TestTrue(TEXT("Mask settings"), !Mask->SRGB && Mask->CompressionSettings == TC_Masks);
	TestTrue(TEXT("Height settings"), !Height->SRGB && Height->Source.GetFormat() == TSF_G16);

	// Every other function once, with a number that is known
	const IClaireonTool::FToolResult Tiles = Run(FString::Printf(TEXT(
		"size 64\n"
		"a = ridged(4) + voronoi(4) + cracks(4) + cells(4) + white(3) + checker(4) + circle() + ring() + box() + scratches(20)\n"
		"b = rotate(repeat(move(warp(sharpen(blur(a)), noise(4)), 0.1, 0.2), 2), 90)\n"
		"c = screen(overlay(contrast(invert(levels(b)), 2), 0.5), grey(hsv(rgb(x, y, angle), 0.5)))\n"
		"d = sqrt(abs(sin(b) * cos(b))) + fract(b) * floor(b) + pow(step(0.5, b), 2) + clamp(b) + lerp(0, 1, b) + min(a, b) + max(a, b) + smoothstep(0, 1, b)\n"
		"%sT_Auto_Tile = seamless(x * 0.5 + y * 0.5) + (c + d) * 0\n"
		"%sT_Auto_Icon = alpha(#ff8000, 0.5) as ui\n"
		"\"%s\" = rgb(1, 0, 0)\n"), *Folder, *Folder, *File));
	TestFalse(TEXT("All functions: ") + Tiles.ErrorMessage, Tiles.bIsError);
	const FImage Tile = Pixels(TEXT("T_Auto_Tile"));
	int32 Seam = 0;
	for (int32 Index = 0; Tile.SizeX == 64 && Index < 64 * 64; ++Index)
	{
		const int32 Here = Tile.AsBGRA8()[Index].R;
		Seam = FMath::Max3(Seam, FMath::Abs(Here - Tile.AsBGRA8()[Index / 64 * 64 + (Index + 1) % 64].R), FMath::Abs(Here - Tile.AsBGRA8()[(Index + 64) % (64 * 64)].R));
	}
	TestTrue(FString::Printf(TEXT("seamless has no jumps, the largest is %d"), Seam), Seam > 0 && Seam < 16);
	const FImage Icon = Pixels(TEXT("T_Auto_Icon"));
	TestTrue(TEXT("Color and alpha"), Icon.SizeX == 64 && Icon.AsBGRA8()[100] == FColor(255, 128, 0, 128));
	TestTrue(TEXT("The file is there"), FPaths::FileExists(File));

	const IClaireonTool::FToolResult Book = Run(FString::Printf(TEXT("size 64x32\nframes 4x2\n%sT_Auto_Book = load(\"%s\").r * t\n"), *Folder, *File));
	TestFalse(TEXT("Flipbook: ") + Book.ErrorMessage, Book.bIsError);
	const FImage Frames = Pixels(TEXT("T_Auto_Book"));
	TestTrue(TEXT("Frames go left to right and down"), Frames.SizeX == 64 && Frames.SizeY == 32 && Frames.AsBGRA8()[8].R == 0 && Frames.AsBGRA8()[24].R == 32 && Frames.AsBGRA8()[20 * 64 + 8].R == 128);

	AssetPath = Folder + TEXT("T_Auto_D");
	TestEqual(TEXT("The texture knows its script"), ReadScript(TEXT("texture_get_text")), Walls);
	const FGuid Old = Color->Source.GetId();
	for (const TCHAR* Wrong : { TEXT("= nope(1)"), TEXT("= noise()"), TEXT("= noise(4, 4, 4, 4, 4)"), TEXT("= noise(4, nope=1)"), TEXT("= 1 +"), TEXT("= (1"), TEXT("= nope"), TEXT("= #12"), TEXT("= load(\"C:/Nope.png\")"), TEXT("= 1 as nope"), TEXT("= ramp(x)"), TEXT("= imagine(nope)"), TEXT("= imagine(\"\")"), TEXT("= imagine(\"wall\", nope=1)"), TEXT("") })
	{
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Run(Walls + Folder + TEXT("T_Auto_New ") + Wrong).bIsError);
	}
	TestTrue(TEXT("Refused: size"), Run(TEXT("size 9000\n") + Folder + TEXT("T_Auto_New = 1")).bIsError);
	TestTrue(TEXT("Refused: nothing to make"), Run(TEXT("a = 1")).bIsError);
	TestTrue(TEXT("Mistakes change nothing"), Color->Source.GetId() == Old && !Find(TEXT("T_Auto_New")));

	TestFalse(TEXT("Update"), Run(FString::Printf(TEXT("size 32\n%sT_Auto_D = #ffffff\n"), *Folder)).bIsError);
	TestTrue(TEXT("The same asset has another picture"), Find(TEXT("T_Auto_D")) == Color && Color->Source.GetSizeX() == 32);
	GEditor->UndoTransaction();
	TestEqual(TEXT("Undo of the picture"), static_cast<int32>(Color->Source.GetSizeX()), 128);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionPreviewTest, FClarionExtendedTestBase, "ClarionExtended.Preview.Assets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionPreviewTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped without rendering"));
		return true;
	}
	const auto Look = [&](const TCHAR* Path, const TCHAR* Times, const TCHAR* Views, FImage& Out)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), Path);
		Args->SetStringField(TEXT("times"), Times);
		Args->SetStringField(TEXT("views"), Views);
		Args->SetNumberField(TEXT("size"), 64);
		const IClaireonTool::FToolResult Result = Call(TEXT("asset_preview"), Args);
		FString File;
		if (!TestFalse(FString(Path) + TEXT(": ") + Result.ErrorMessage, Result.bIsError) || !TestTrue(TEXT("A file is named"), Result.Data->TryGetStringField(TEXT("file"), File)))
		{
			return false;
		}
		const bool bRead = FImageUtils::LoadImage(*File, Out);
		IFileManager::Get().Delete(*File);
		Out.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		return TestTrue(TEXT("The file is a picture"), bRead);
	};
	const auto Spread = [](const FImage& Image)
	{
		int32 Low = 255;
		int32 High = 0;
		for (const FColor& Pixel : Image.AsBGRA8())
		{
			Low = FMath::Min<int32>(Low, Pixel.G);
			High = FMath::Max<int32>(High, Pixel.G);
		}
		return High - Low;
	};
	FImage Image;
	if (Look(TEXT("/Engine/EngineMaterials/WorldGridMaterial"), TEXT(""), TEXT(""), Image))
	{
		TestTrue(TEXT("The ball is lit"), Image.SizeX == 64 && Spread(Image) > 40);
	}
	if (Look(TEXT("/Engine/BasicShapes/Cone"), TEXT(""), TEXT("0 -20; 90 -20"), Image))
	{
		TestTrue(TEXT("One row per view"), Image.SizeX == 64 && Image.SizeY == 130 && Spread(Image) > 40);
	}
	if (Look(TEXT("/Engine/EngineResources/DefaultTexture"), TEXT(""), TEXT(""), Image))
	{
		TestTrue(TEXT("The texture has its pattern"), Spread(Image) > 20);
	}
	if (Look(TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight"), TEXT("0.5, 1.5"), TEXT(""), Image))
	{
		TestTrue(TEXT("One column per time"), Image.SizeX == 130 && Spread(Image) > 40);
	}
	for (const TCHAR* Wrong : { TEXT("times"), TEXT("views"), TEXT("background"), TEXT("shape"), TEXT("asset_path") })
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("asset_path"), TEXT("/Engine/EngineMaterials/WorldGridMaterial"));
		Args->SetStringField(Wrong, TEXT("nope"));
		TestTrue(FString::Printf(TEXT("Refused: %s"), Wrong), Call(TEXT("asset_preview"), Args).bIsError);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionRequestTest, FClarionExtendedTestBase, "ClarionExtended.Safety.Requests",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionRequestTest::RunTest(const FString& Parameters)
{
	const auto Problem = [](const TCHAR* Host, const TCHAR* Origin, const TCHAR* Type)
	{
		FHttpServerRequest Request;
		for (const TPair<const TCHAR*, const TCHAR*>& Header : { MakeTuple(TEXT("host"), Host), MakeTuple(TEXT("origin"), Origin), MakeTuple(TEXT("content-type"), Type) })
		{
			if (*Header.Value)
			{
				Request.Headers.Add(Header.Key, { Header.Value });
			}
		}
		return FClaireonServer::FindRequestProblem(Request);
	};
	const TCHAR* Json = TEXT("application/json");
	for (const TCHAR* Host : { TEXT(""), TEXT("localhost"), TEXT("LOCALHOST:52723"), TEXT("127.0.0.1:52723"), TEXT("[::1]:52723"), TEXT("[::1]") })
	{
		TestEqual(FString::Printf(TEXT("Host '%s' is fine"), Host), Problem(Host, TEXT(""), Json), FString());
	}
	for (const TCHAR* Host : { TEXT("localhost.evil.com"), TEXT("evil.com"), TEXT("127.0.0.1.evil.com:80"), TEXT("evil-localhost"), TEXT("localhost:80@evil.com"), TEXT("localhost:"), TEXT("192.168.0.5:52723") })
	{
		TestTrue(FString::Printf(TEXT("Host '%s' is refused"), Host), Problem(Host, TEXT(""), Json).Contains(TEXT("Host header")));
	}
	TestEqual(TEXT("A page of this computer"), Problem(TEXT("localhost:1"), TEXT("http://localhost:3000"), Json), FString());
	for (const TCHAR* Origin : { TEXT("http://localhost.evil.com"), TEXT("https://evil.com"), TEXT("null"), TEXT("file://"), TEXT("ftp://localhost"), TEXT("http://evil.com/?localhost") })
	{
		TestTrue(FString::Printf(TEXT("Origin '%s' is refused"), Origin), Problem(TEXT("localhost"), Origin, Json).Contains(TEXT("Origin header")));
	}
	TestEqual(TEXT("A charset is fine"), Problem(TEXT("localhost"), TEXT(""), TEXT("application/json; charset=utf-8")), FString());
	for (const TCHAR* Type : { TEXT(""), TEXT("text/plain"), TEXT("application/x-www-form-urlencoded"), TEXT("text/plain;application/json") })
	{
		TestTrue(FString::Printf(TEXT("Content type '%s' is refused"), Type), Problem(TEXT("localhost"), TEXT(""), Type).Contains(TEXT("Content-Type")));
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionScriptErrorTest, FClarionExtendedTestBase, "ClarionExtended.Safety.ScriptErrors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionScriptErrorTest::RunTest(const FString& Parameters)
{
	const auto Run = [this](const TCHAR* Code)
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("code"), Code);
		Args->SetBoolField(TEXT("quiet"), true);
		return Call(TEXT("python_execute"), Args);
	};
	const IClaireonTool::FToolResult Failed = Run(TEXT("print('before')\nraise ValueError('broken here')"));
	TestTrue(TEXT("A failed script is an error: ") + Failed.ErrorMessage, Failed.bIsError && Failed.ErrorMessage.Contains(TEXT("line 2")) && Failed.ErrorMessage.Contains(TEXT("ValueError: broken here")));
	TestTrue(TEXT("What it printed is there: ") + Failed.Logs, Failed.Logs.Contains(TEXT("before")));
	TestTrue(TEXT("Its own frames only"), !Failed.ErrorMessage.Contains(TEXT("_mcp_user_code")));
	TestTrue(TEXT("A syntax error"), Run(TEXT("x = (")).ErrorMessage.Contains(TEXT("SyntaxError")));
	TestTrue(TEXT("The next one is clean"), !Run(TEXT("print(1)")).bIsError);
	TestTrue(TEXT("sys.exit() is a normal end"), !Run(TEXT("import sys\nsys.exit()")).bIsError);
	TestTrue(TEXT("sys.exit with a reason is not"), Run(TEXT("import sys\nsys.exit('no level')")).ErrorMessage.Contains(TEXT("no level")));

	const IClaireonTool::FToolResult Dropped = Run(TEXT("claireon.map_open_async(mapPath='/Engine/Maps/Entry')\nraise ValueError('later')"));
	TestTrue(TEXT("A failed script opens no map: ") + Dropped.ErrorMessage, Dropped.bIsError && Dropped.ErrorMessage.Contains(TEXT("1 queued map or PIE action(s) dropped")) && !FClaireonBridge::HasDeferredActions());

	// The stop ends every running script, so also the one that started this test with immediate=true
	if (ClaireonTool_ExecutePython::IsPythonExecutionInProgress())
	{
		return true;
	}
	// The same way as Ctrl+., the script swallows everything it can
	FClaireonServer* Server = FModuleManager::GetModuleChecked<FClaireonModule>(TEXT("Claireon")).GetServer();
	const TFuture<void> Key = Async(EAsyncExecution::Thread, []()
	{
		FPlatformProcess::Sleep(0.3f);
		FClaireonBridge::bStopRequested = true;
	});
	const double Start = FPlatformTime::Seconds();
	const IClaireonTool::FToolResult Stopped = Run(TEXT("import time\nend = time.time() + 20\nwhile time.time() < end:\n    try:\n        claireon.tool_search(tool_name='bp_save')\n    except Exception:\n        pass"));
	Key.Wait();
	TestTrue(TEXT("Stopped at once: ") + Stopped.ErrorMessage, Stopped.bIsError && Stopped.ErrorMessage.Contains(TEXT("Ctrl+.")) && FPlatformTime::Seconds() - Start < 3.0);
	TestTrue(TEXT("New calls wait for the user"), Server->IsUserStopActive() && !FClaireonBridge::bStopRequested);
	Server->ClearUserStop();
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionUnsavedTest, FClarionExtendedTestBase, "ClarionExtended.Safety.UnsavedWork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionUnsavedTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	if (!MakeBlueprint() || !ApplyOk(TEXT("p = PrintString")))
	{
		return false;
	}
	const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("code"), TEXT("claireon.map_open_async(mapPath='/Engine/Maps/Entry')"));
	const IClaireonTool::FToolResult Open = Call(TEXT("python_execute"), Args);
	TestTrue(TEXT("The call that asked for the map is told why it stays: ") + Open.ErrorMessage, Open.bIsError && Open.ErrorMessage.Contains(TEXT("/Engine/Maps/Entry")) && Open.ErrorMessage.Contains(AssetPath));
	FString FileName;
	TestFalse(TEXT("Nothing was saved on the way"), FPackageName::DoesPackageExist(AssetPath, &FileName));

	// A spawn node without a class does not compile
	AddExpectedError(TEXT("must have a"), EAutomationExpectedErrorFlags::Contains, 0);
	Apply(TEXT("e = event Broken\ns = SpawnActorFromClass actor_class=Actor\ne -> s"));
	for (const UEdGraphNode* Node : EventGraph()->Nodes)
	{
		if (UEdGraphPin* Class = Node->FindPin(TEXT("Class")))
		{
			Class->DefaultObject = nullptr;
		}
	}
	const TSharedRef<FJsonObject> Save = MakeShared<FJsonObject>();
	Save->SetStringField(TEXT("asset_path"), AssetPath);
	const IClaireonTool::FToolResult Saved = Call(TEXT("bp_save"), Save);
	TestTrue(TEXT("A Blueprint with compile errors is not saved: ") + Saved.ErrorMessage, Saved.bIsError && Saved.ErrorMessage.Contains(TEXT("does not compile")) && !FPackageName::DoesPackageExist(AssetPath, &FileName));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FClarionRollBackTest, FClarionExtendedTestBase, "ClarionExtended.Safety.RollBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FClarionRollBackTest::RunTest(const FString& Parameters)
{
	ON_SCOPE_EXIT { Cleanup(); };
	USoundClass* Sound = MakeAsset<USoundClass>(TEXT("/Game/__MCPTests/Auto/SC_RollBack"));
	Sound->GetPackage()->SetDirtyFlag(false);
	{
		FClaireonScriptTransaction Transaction({ Sound });
		Sound->Properties.Volume = 5.0f;
		Sound->MarkPackageDirty();
		const FString Left = Transaction.RollBack();
		TestTrue(TEXT("Rolled back: ") + Left, Left.Contains(TEXT("nothing was changed")) && Sound->Properties.Volume == 1.0f && !Sound->GetPackage()->IsDirty());
	}
	{
		FScopedTransaction Outer(INVTEXT("Clarion Extended test"));
		FClaireonScriptTransaction Transaction({ Sound });
		Sound->Properties.Volume = 5.0f;
		const FString Left = Transaction.RollBack();
		TestTrue(TEXT("Inside another step it says that the lines stay: ") + Left, Left.Contains(TEXT("stay")) && Sound->Properties.Volume == 5.0f);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
