// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class FScopedTransaction;

/** The undo step of a text script, taken back when the script fails half way */
class FClaireonScriptTransaction
{
public:
	explicit FClaireonScriptTransaction(const TArray<UObject*>& Assets);
	~FClaireonScriptTransaction();

	/** Closes the undo step, the changes stay */
	void End();

	/** Undoes what ran so far, returns the note of what is left for the error message */
	FString RollBack();

private:
	TUniquePtr<FScopedTransaction> Transaction;
	/** Packages without other unsaved work */
	TArray<TWeakObjectPtr<UPackage>> Clean;
	FGuid Id;
};
