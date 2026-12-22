// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Shows, downloads or stops the local image model */
class CLAIREON_API ClaireonTool_ImageModelSetup : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("image"); }
	virtual FString GetOperation() const override { return TEXT("model_setup"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};

/** Draws a picture from a description */
class CLAIREON_API ClaireonTool_ImageGenerate : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("image"); }
	virtual FString GetOperation() const override { return TEXT("generate"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual TArray<FString> GetSearchKeywords() const override { return { TEXT("texture"), TEXT("picture"), TEXT("draw"), TEXT("ai"), TEXT("neural"), TEXT("diffusion"), TEXT("prompt") }; }
};
