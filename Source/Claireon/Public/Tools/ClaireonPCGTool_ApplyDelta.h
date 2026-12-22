// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

class UPCGGraph;

/**
 * PCG apply_delta MCP tool: a text script, or a batch of JSON
 * entries for FClaireonDeltaApplicator_PCGGraph.
 */
class CLAIREON_API FClaireonPCGTool_ApplyDelta : public IClaireonTool
{
public:
	virtual FString GetCategory() const override;
	virtual FString GetOperation() const override;
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual EClaireonToolSessionMode GetSessionMode() const override { return EClaireonToolSessionMode::RequiresSession; }
	virtual bool RequiresNoPIE() const override { return true; }

	/** The graph of session_id or asset_path */
	static UPCGGraph* Load(const TSharedPtr<FJsonObject>& Arguments, FString& OutError);

private:
	FToolResult RunScript(const TSharedPtr<FJsonObject>& Arguments, const FString& Script);
};
