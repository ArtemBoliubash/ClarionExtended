// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Gives the reply of a long call again, a client can stop waiting before it is ready */
class CLAIREON_API ClaireonTool_LastResult : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("mcp"); }
	virtual FString GetOperation() const override { return TEXT("last_result"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
