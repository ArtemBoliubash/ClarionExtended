// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** MetaSound graph as the text that metasound_apply_delta takes as a script */
class CLAIREON_API ClaireonMetaSoundTool_GetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("metasound"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;

	/** The MetaSound Source or Patch of asset_path */
	static UObject* Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError);
};
