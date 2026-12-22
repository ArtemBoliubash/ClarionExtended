// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Lists the node classes of PCG graphs */
class CLAIREON_API ClaireonPCGGraphTool_ListNodeTypes : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("pcg"); }
	virtual FString GetOperation() const override;
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
