// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

/**
 * Static utility that saves all dirty packages before crash-risk operations
 * (Python execution, deferred world-transition actions).
 *
 * Controlled by UClaireonSettings auto-save properties, off by default. Nothing
 * is saved after a caught crash.
 */
class FClaireonAutoSave
{
public:
	/**
	 * Save all dirty packages if auto-save is enabled and the debounce
	 * interval has elapsed. No-ops during PIE or after a caught crash.
	 *
	 * This writes to disk with no prompt, no source-control consultation and no
	 * path filter, over every dirty world AND content package -- so it can and
	 * does persist throwaway edits (a temp actor placed by level_place_actor)
	 * into tracked assets. Callers MUST surface OutSavedPackageNames in their
	 * result envelope; an unreported write is how those edits leak unnoticed.
	 *
	 * @param bIsPythonExecution  true when called before Python execution
	 *                            (checks bAutoSaveBeforePythonExecution setting).
	 *                            false when called before deferred actions
	 *                            (checks bAutoSaveBeforeDeferredActions setting).
	 * @param OutSavedPackageNames  Optional. Populated with the long package name
	 *                            of every package written. Empty when nothing was
	 *                            saved.
	 * @return Number of packages saved, or 0 if skipped.
	 */
	static int32 SaveIfNeeded(bool bIsPythonExecution, TArray<FString>* OutSavedPackageNames = nullptr);

private:
	/** Timestamp of the last successful auto-save (for debounce). */
	static double LastSaveTimeSeconds;
};
