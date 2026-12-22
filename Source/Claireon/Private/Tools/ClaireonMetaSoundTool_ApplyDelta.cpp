// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMetaSoundTool_ApplyDelta.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonMetaSoundScript.h"
#include "Tools/ClaireonMetaSoundTool_GetText.h"
#include "Tools/ClaireonTool_ApplyBlueprintDelta.h"
#include "Tools/FToolSchemaBuilder.h"

#include "Editor.h"
#include "MetasoundDocumentBuilderRegistry.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundEditorSubsystem.h"
#include "ScopedTransaction.h"

FString ClaireonMetaSoundTool_ApplyDelta::GetDescription() const
{
	return TEXT("Edit a MetaSound Source or Patch with 'script', short text. It is the text metasound_get_text shows. The whole script is checked on a copy first, an error changes nothing.");
}

TSharedPtr<FJsonObject> ClaireonMetaSoundTool_ApplyDelta::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("MetaSound asset path"), true);
	S.AddString(TEXT("script"), TEXT("Edits as text, the form metasound_get_text shows. 'Wave_Player.Mono as Player' makes a node (or the path of another MetaSound), '#Player' or '#id' edits it, "
		"indented under it 'Loop = true' sets a pin and 'Play <- Inputs.OnPlay' or 'In <- #id.Out' links it ('In <- None' cuts it). "
		"Not indented: 'Inputs.Gain:Float = 0.5', 'Outputs.Level:Float <- #id.Out', 'Variables.Last:Float = 0' with 'Variables.Last <- #id.Out' to set it, "
		"'Interfaces += Name', 'OutputFormat = Stereo'. 'Preset = /Game/Path' makes a preset of another MetaSound, 'del Inputs.Name' there takes the value of the parent. "
		"'Comment' with 'Text = ...' and 'Nodes = #a, #b' is a box around the nodes. 'del #id', 'del Inputs.Name', '# not run'."), true);
	S.AddBoolean(TEXT("save"), TEXT("Save, a read-only file is checked out first."));
	S.AddBoolean(TEXT("dry_run"), TEXT("Only check it."));
	return S.Build();
}

bool ClaireonMetaSoundTool_ApplyDelta::Check(UObject* Asset, const FString& Script, FString& OutError)
{
	using namespace Metasound::Frontend;
	// A builder takes only an object that counts as an asset
	UPackage* Package = CreatePackage(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/Claireon/MetaSoundCheck")).ToString());
	UObject* Copy = DuplicateObject<UObject>(Asset, Package, Asset->GetFName());
	Copy->SetFlags(RF_Public);
	Copy->ClearFlags(RF_Standalone | RF_Transactional);
	IDocumentBuilderRegistry& Registry = IDocumentBuilderRegistry::GetChecked();
	FMetaSoundFrontendDocumentBuilder& Builder = Registry.FindOrBeginBuilding(Copy);
	const bool bOk = FClaireonMetaSoundScript(Copy, Builder).Run(Script, OutError);
	Registry.FinishBuilding(FMetasoundFrontendClassName(Builder.GetConstDocumentChecked().RootGraph.Metadata.GetClassName()), FTopLevelAssetPath(Copy), true);
	Copy->ClearFlags(RF_Public);
	Package->SetDirtyFlag(false);
	return bOk;
}

IClaireonTool::FToolResult ClaireonMetaSoundTool_ApplyDelta::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Error;
	FString Script;
	Arguments->TryGetStringField(TEXT("script"), Script);
	UObject* Asset = ClaireonMetaSoundTool_GetText::Load(Arguments, Error);
	if (!Asset)
	{
		return MakeErrorResult(Error);
	}
	if (!Check(Asset, Script, Error))
	{
		return MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error + TEXT(" (nothing was changed)")));
	}
	bool bFlag = false;
	if (Arguments->TryGetBoolField(TEXT("dry_run"), bFlag) && bFlag)
	{
		return MakeSuccessResult(MakeShared<FJsonObject>(), TEXT("dry run ok"));
	}

	FMetaSoundFrontendDocumentBuilder& Builder = Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(Asset);
	FClaireonMetaSoundScript Runner(Asset, Builder);
	{
		const FScopedTransaction Transaction(NSLOCTEXT("Claireon", "ApplyMetaSoundScript", "[Claireon] Apply Script"));
		Asset->SetFlags(RF_Transactional);
		Asset->Modify();
		const bool bOk = Runner.Run(Script, Error);
		Runner.PlaceNew();
		Cast<IMetaSoundDocumentInterface>(Asset)->ConformObjectToDocument();
		// Compiles the sound and refreshes an open editor
		GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>()->RegisterGraphWithFrontend(*Asset, true);
		if (!bOk)
		{
			return MakeErrorResult(ClaireonTool_ApplyBlueprintDelta::WithCode(Error));
		}
	}
	Asset->MarkPackageDirty();
	FString Status = Runner.Report();
	const bool bSaved = Arguments->TryGetBoolField(TEXT("save"), bFlag) && bFlag && ClaireonAssetUtils::SaveAsset(Asset, Error);
	if (bFlag)
	{
		Status += bSaved ? TEXT("\nsaved") : *(TEXT("\nNOT saved: ") + Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("saved"), bSaved);
	return MakeSuccessResult(Data, Status);
}
