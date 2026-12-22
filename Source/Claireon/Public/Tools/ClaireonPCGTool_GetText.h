// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** PCG graph as the text that pcg_apply_delta takes as a script */
class CLAIREON_API ClaireonPCGTool_GetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("pcg"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
