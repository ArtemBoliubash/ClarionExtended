// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Makes an empty asset of any class */
class CLAIREON_API ClaireonTool_AssetCreate : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("asset"); }
	virtual FString GetOperation() const override { return TEXT("create"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }
};
