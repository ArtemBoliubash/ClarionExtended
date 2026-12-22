// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Edits a Niagara System with a text script */
class CLAIREON_API FClaireonNiagaraTool_ApplyDelta : public IClaireonTool
{
public:
	virtual FString GetCategory() const override;
	virtual FString GetOperation() const override;
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }

private:
	/** Checks the script on a copy, then runs it on the system */
	FToolResult RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script);
};
