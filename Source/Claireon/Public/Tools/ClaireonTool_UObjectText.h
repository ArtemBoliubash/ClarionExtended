// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

class UBlendSpace;

/** Data Asset, table or another plain asset as 'Name = value' lines */
class CLAIREON_API ClaireonTool_UObjectGetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("uobject"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};

/** Sets many properties of one or several assets with a script */
class CLAIREON_API ClaireonTool_UObjectApplyScript : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("uobject"); }
	virtual FString GetOperation() const override { return TEXT("apply_script"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }

private:
	struct FPart
	{
		UObject* Asset = nullptr;
		/** Line numbers and lines */
		TArray<TPair<int32, FString>> Lines;
	};
	static bool Parse(const FString& AssetPath, const FString& Script, TArray<FPart>& OutParts, FString& OutError);
	/** Refuses samples of another skeleton or at one place, builds the triangles */
	static bool CheckSamples(UBlendSpace* BlendSpace, FString& OutError);
	/** With bCheckOnly nothing but copies is changed */
	static bool RunLines(UObject* Object, const FPart& Part, bool bCheckOnly, FString& OutError);
};
