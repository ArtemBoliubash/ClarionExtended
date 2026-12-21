// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

class UWidgetBlueprint;

/**
 * WidgetBP apply_delta MCP tool. Thin wrapper around
 * FClaireonDeltaApplicator_WidgetBP. Connect phase = reparent (D5).
 */
class CLAIREON_API FClaireonWidgetBPTool_ApplyDelta : public IClaireonTool
{
public:
	virtual FString GetCategory() const override;
	virtual FString GetOperation() const override;
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual EClaireonToolSessionMode GetSessionMode() const override { return EClaireonToolSessionMode::RequiresSession; }
	virtual bool RequiresNoPIE() const override { return true; }

	/** Widget Blueprint of the session_id or asset_path argument */
	static UWidgetBlueprint* Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError);

private:
	FToolResult RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script);
};
