// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMetaSoundTool_GetText.h"
#include "Tools/ClaireonMetaSoundScript.h"
#include "Tools/FToolSchemaBuilder.h"

#include "MetasoundDocumentInterface.h"
#include "MetasoundDocumentBuilderRegistry.h"

FString ClaireonMetaSoundTool_GetText::GetDescription() const
{
	return TEXT("Read a MetaSound Source or Patch as short text: changed properties, 'Inputs.Name:Type = value', 'Variables.Name:Type = value', "
				"'Class #id' for every node, sources first, with its changed values and 'Pin <- #id.Pin' links, then the links into 'Outputs.Name:Type'. "
				"A preset shows its parent and the inputs it overrides. The same text is the script of metasound_apply_delta. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonMetaSoundTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("MetaSound asset path"), true);
	return S.Build();
}

UObject* ClaireonMetaSoundTool_GetText::Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError)
{
	FString Path;
	Arguments->TryGetStringField(TEXT("asset_path"), Path);
	UObject* Asset = LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	OutError = FString::Printf(TEXT("'%s' is no MetaSound"), *Path);
	return Cast<IMetaSoundDocumentInterface>(Asset) ? Asset : nullptr;
}

IClaireonTool::FToolResult ClaireonMetaSoundTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Error;
	UObject* Asset = Load(Arguments, Error);
	if (!Asset)
	{
		return MakeErrorResult(Error);
	}
	FMetaSoundFrontendDocumentBuilder& Builder = Metasound::Frontend::IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(Asset);
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonMetaSoundScript(Asset, Builder).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Asset->GetName()));
}
