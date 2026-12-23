// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonScriptTransaction.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/ITransaction.h"
#include "ScopedTransaction.h"

FClaireonScriptTransaction::FClaireonScriptTransaction(const TArray<UObject*>& Assets)
{
	const bool bOwn = !GEditor->IsTransactionActive();
	for (const UObject* Asset : Assets)
	{
		if (!Asset->GetPackage()->IsDirty())
		{
			Clean.AddUnique(Asset->GetPackage());
		}
	}
	Transaction = MakeUnique<FScopedTransaction>(NSLOCTEXT("Claireon", "ApplyScript", "[Claireon] Apply Script"));
	for (UObject* Asset : Assets)
	{
		Asset->SetFlags(RF_Transactional);
		Asset->Modify();
	}
	Id = bOwn && GUndo ? GUndo->GetContext().TransactionId : FGuid();
}

FClaireonScriptTransaction::~FClaireonScriptTransaction() = default;

void FClaireonScriptTransaction::End()
{
	Transaction.Reset();
}

FString FClaireonScriptTransaction::RollBack()
{
	End();
	if (!Id.IsValid())
	{
		return TEXT(" (the lines before it stay in the asset: a transaction group is open, roll it back to undo them)");
	}
	if (GEditor->Trans->GetUndoContext(false).TransactionId != Id || !GEditor->UndoTransaction(/*bCanRedo=*/false))
	{
		return TEXT(" (the lines before it stay in the asset and could not be undone, read it again before the next edit)");
	}
	for (const TWeakObjectPtr<UPackage>& Package : Clean)
	{
		if (Package.IsValid())
		{
			Package->SetDirtyFlag(false);
		}
	}
	return TEXT(" (rolled back, nothing was changed)");
}
