// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Level Sequence as the text that level_sequence_apply_delta takes as a script */
class CLAIREON_API ClaireonLevelSequenceTool_GetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("level_sequence"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
