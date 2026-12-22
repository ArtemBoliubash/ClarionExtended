// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Edits a material, material function or material instance with a text script */
class CLAIREON_API FClaireonMaterialTool_ApplyDelta : public IClaireonTool
{
public:
	virtual FString GetCategory() const override;
	virtual FString GetOperation() const override;
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }

	/** The material or material function of session_id or asset_path */
	static UObject* Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError);

private:
	FToolResult RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script);
};
