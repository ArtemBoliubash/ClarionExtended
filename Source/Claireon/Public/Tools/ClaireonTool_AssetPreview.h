// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

struct FImage;

/** Takes pictures of an asset so an agent can look at it */
class CLAIREON_API ClaireonTool_AssetPreview : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("asset"); }
	virtual FString GetOperation() const override { return TEXT("preview"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual TArray<FString> GetSearchKeywords() const override { return { TEXT("picture"), TEXT("render"), TEXT("screenshot"), TEXT("thumbnail"), TEXT("look"), TEXT("effect"), TEXT("material"), TEXT("texture") }; }

private:
	/** The color of a texture and its alpha when there is one */
	static bool ShootTexture(UObject* Asset, int32 Size, TArray<FImage>& OutCells, FString& OutNote);

	/** Materials that are drawn on the screen */
	static bool ShootFlatMaterial(UObject* Asset, int32 Size, FImage& OutImage);

	/** Lets shaders and textures get ready, false when they take too long */
	static bool WaitForCompiling(double Seconds);
};
