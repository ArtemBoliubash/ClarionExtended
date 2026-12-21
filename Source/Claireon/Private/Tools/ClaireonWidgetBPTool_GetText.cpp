// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonWidgetBPTool_GetText.h"
#include "Tools/ClaireonWidgetBPTool_ApplyDelta.h"
#include "Tools/ClaireonWidgetScript.h"
#include "Tools/FToolSchemaBuilder.h"
#include "WidgetBlueprint.h"

FString ClaireonWidgetBPTool_GetText::GetDescription() const
{
	return TEXT("Read the widget tree of a Widget Blueprint as short indented text: 'Class #Name' lines, properties that differ "
				"from the defaults, 'Slot.X' for the placement in the panel, 'slot #Name' for named slots. The same text is the "
				"script of widgetbp_apply_delta. Bindings and animations are not in it. Stateless / read-only / non-session.");
}

TSharedPtr<FJsonObject> ClaireonWidgetBPTool_GetText::GetInputSchema() const
{
	FToolSchemaBuilder S;
	S.AddString(TEXT("asset_path"), TEXT("Widget Blueprint asset path"), true);
	return S.Build();
}

IClaireonTool::FToolResult ClaireonWidgetBPTool_GetText::Execute(const TSharedPtr<FJsonObject>& Arguments)
{
	FString Error;
	UWidgetBlueprint* Blueprint = FClaireonWidgetBPTool_ApplyDelta::Load(Arguments, Error);
	if (!Blueprint)
	{
		return MakeErrorResult(Error);
	}
	const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetStringField(TEXT("text"), FClaireonWidgetScript(Blueprint, Blueprint->WidgetTree).Write());
	return MakeSuccessResult(Data, FString::Printf(TEXT("Read %s"), *Blueprint->GetName()));
}
