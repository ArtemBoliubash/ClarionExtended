// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Niagara System as the text that niagara_apply_delta takes as a script */
class CLAIREON_API ClaireonNiagaraTool_GetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("niagara"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
