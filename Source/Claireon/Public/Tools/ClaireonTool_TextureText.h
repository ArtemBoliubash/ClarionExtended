// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

class UTexture2D;

/** Makes textures from a script of patterns and math */
class CLAIREON_API ClaireonTool_TextureApplyScript : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("texture"); }
	virtual FString GetOperation() const override { return TEXT("apply_script"); }
	virtual FString GetDescription() const override;
	virtual FString GetPatterns() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }
	virtual TArray<FString> GetSearchKeywords() const override { return { TEXT("generate"), TEXT("noise"), TEXT("image"), TEXT("normal"), TEXT("roughness"), TEXT("flipbook"), TEXT("import"), TEXT("procedural"), TEXT("mask") }; }

private:
	/** What a texture is made for, taken from its name when the script does not say it */
	static FString KindOf(const FString& Path, const FString& Kind, int32 Channels);
};

/** Script a texture was made with */
class CLAIREON_API ClaireonTool_TextureGetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("texture"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
