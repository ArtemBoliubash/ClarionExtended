// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Anim graphs and state machines as the text that animbp_apply_delta takes as a script */
class CLAIREON_API ClaireonTool_AnimGraphGetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("animbp"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
