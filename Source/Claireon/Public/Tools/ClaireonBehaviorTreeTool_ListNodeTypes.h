// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Lists the node classes of Behavior Trees */
class CLAIREON_API ClaireonBehaviorTreeTool_ListNodeTypes : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("behaviortree"); }
	virtual FString GetOperation() const override;
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};
