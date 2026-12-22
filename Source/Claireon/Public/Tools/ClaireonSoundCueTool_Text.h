// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Sound Cue as text */
class CLAIREON_API ClaireonSoundCueTool_GetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("soundcue"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};

/** Edits it with a script in the same form */
class CLAIREON_API ClaireonSoundCueTool_ApplyDelta : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("soundcue"); }
	virtual FString GetOperation() const override { return TEXT("apply_delta"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }
};
