// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Edits a MetaSound graph with a text script */
class CLAIREON_API ClaireonMetaSoundTool_ApplyDelta : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("metasound"); }
	virtual FString GetOperation() const override { return TEXT("apply_delta"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }

private:
	/** Runs the script on a copy that is thrown away */
	static bool Check(UObject* Asset, const FString& Script, FString& OutError);
};
