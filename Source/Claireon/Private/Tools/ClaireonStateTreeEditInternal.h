// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT
//
// File-local helpers shared across the decomposed State Tree edit tools.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "ClaireonSettings.h"
#include "Tools/ClaireonStateTreeEditToolBase.h"
#include "Tools/ClaireonStateTreeHelpers.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorNode.h"
#include "StateTreeTypes.h"
#include "Misc/EngineVersionComparison.h"
#if UE_VERSION_OLDER_THAN(5, 8, 0)
#include "StateTreePropertyBindings.h"
#else
#include "PropertyBindingPath.h"
#endif

// 5.8 removed FStateTreePropertyPath (and the FStateTreeEditorPropertyBindings
// AddPropertyBinding/RemovePropertyBindings/AddFunctionPropertyBinding entry
// points) in favor of FPropertyBindingPath and the FPropertyBindingBindingCollection API.
#if UE_VERSION_OLDER_THAN(5, 8, 0)
using FClaireonPropertyPath = FStateTreePropertyPath;
#else
using FClaireonPropertyPath = FPropertyBindingPath;
#endif

namespace ClaireonStateTreeEditInternal
{

	// Applies the spill-budget truncation policy to a single string field on `Data`.
	// Mutates `Data` in place:
	//   - InlineFieldName: written with a truncated-with-hint copy if `FullText` exceeds
	//     the inline budget, otherwise the full text byte-for-byte.
	//   - FullFieldName: written with the original full-fidelity text iff truncation
	//     triggered (so the gate can route it to disk if it alone exceeds threshold).
	//   - <InlineFieldName>_truncated, _truncation_bytes, _full_field: structured
	//     detection scalars, only set when truncation triggers.
	//
	// The inline budget is `UClaireonSettings::Get()->ResultSpillThresholdBytes / 4`,
	// re-read at every call so an operator's settings change takes effect on the next
	// tool invocation. The budget is measured in UTF-8 bytes; the slice respects UTF-8
	// code-point boundaries (it never lands in the middle of a multi-byte character).
	inline void ApplyStructuredSpill(
		FJsonObject& Data,
		const TCHAR* InlineFieldName,
		const TCHAR* FullFieldName,
		const FString& FullText)
	{
		const int32 ThresholdBytes = UClaireonSettings::Get()->ResultSpillThresholdBytes;
		const int32 BudgetBytes = ThresholdBytes / 4;

		// Convert to UTF-8 to measure the real byte cost.
		FTCHARToUTF8 Utf8(*FullText);
		const int32 Utf8Length = Utf8.Length();

		if (Utf8Length <= BudgetBytes)
		{
			// No truncation needed. Inline shape is byte-identical to today.
			Data.SetStringField(InlineFieldName, FullText);
			return;
		}

		// Find a UTF-8 code-point boundary at or before BudgetBytes. Bytes 0x80-0xBF
		// (binary 10xxxxxx) are continuation bytes; back up to a leading byte.
		const ANSICHAR* Utf8Bytes = Utf8.Get();
		int32 CutBytes = BudgetBytes;
		while (CutBytes > 0 && (static_cast<uint8>(Utf8Bytes[CutBytes]) & 0xC0) == 0x80)
		{
			--CutBytes;
		}

		// Convert the truncated UTF-8 prefix back to TCHAR for FString assembly.
		FUTF8ToTCHAR Truncated(Utf8Bytes, CutBytes);
		FString InlineText(Truncated.Length(), Truncated.Get());
		InlineText += FString::Printf(TEXT("\n[truncated; full text in field '%s']"), FullFieldName);

		Data.SetStringField(InlineFieldName, InlineText);
		Data.SetStringField(FullFieldName, FullText);

		// Structured detection trio. Agents must read these, not string-match the hint.
		const FString TruncatedKey = FString::Printf(TEXT("%s_truncated"), InlineFieldName);
		const FString TruncationBytesKey = FString::Printf(TEXT("%s_truncation_bytes"), InlineFieldName);
		const FString FullFieldKey = FString::Printf(TEXT("%s_full_field"), InlineFieldName);
		Data.SetBoolField(TruncatedKey, true);
		Data.SetNumberField(TruncationBytesKey, BudgetBytes);
		Data.SetStringField(FullFieldKey, FullFieldName);
	}
}
