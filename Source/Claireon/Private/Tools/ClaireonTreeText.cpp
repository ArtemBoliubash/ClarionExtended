// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTreeText.h"

bool FClaireonTreeText::IsLink(const FString& Text)
{
	const int32 Arrow = Text.Find(TEXT("<-"));
	const int32 Quote = Text.Find(TEXT("\""));
	return Arrow > 0 && (Quote == INDEX_NONE || Arrow < Quote) && !Text.Left(Arrow).Contains(TEXT("="));
}

bool FClaireonTreeText::IsOutLink(const FString& Text)
{
	const int32 Arrow = Text.Find(TEXT(" -> "));
	return Arrow > 0 && !Text.Left(Arrow).Contains(TEXT("=")) && !Text.Left(Arrow).Contains(TEXT("\""));
}

bool FClaireonTreeText::ParseNodeLine(const FString& Text, FNodeLine& Out, FString& OutError)
{
	TArray<FString> Words;
	Text.ParseIntoArrayWS(Words);
	for (int32 Word = 0; Word < Words.Num(); ++Word)
	{
		if (Words[Word] == TEXT("as") && Words.IsValidIndex(Word + 1))
		{
			Out.Name = Words[++Word].Replace(TEXT("#"), TEXT(""));
		}
		else if (Words[Word] == TEXT("at") && Words.IsValidIndex(Word + 1) && Words[Word + 1].IsNumeric())
		{
			Out.Index = FCString::Atoi(*Words[++Word]);
		}
		else if (Words[Word].StartsWith(TEXT("#")))
		{
			Out.Id = Words[Word].Mid(1);
		}
		else if (Out.Class.IsEmpty())
		{
			Out.Class = Words[Word].Replace(TEXT("@"), TEXT(""));
		}
		else
		{
			OutError = FString::Printf(TEXT("'%s' is not expected here, a node line is 'Class', 'Class as name at 0' or '#id'"), *Words[Word]);
			return false;
		}
	}
	return true;
}

bool FClaireonTreeText::HasScriptOption(const TSharedPtr<FJsonObject>& Arguments, FString& OutError)
{
	for (const TCHAR* Option : { TEXT("dry_run"), TEXT("save"), TEXT("compile") })
	{
		bool bOn = false;
		if (Arguments->TryGetBoolField(Option, bOn) && bOn)
		{
			OutError = FString::Printf(TEXT("%s works only with 'script', nothing was changed"), Option);
			return true;
		}
	}
	return false;
}

bool FClaireonTreeText::IsFromOther(const FString& Script, TFunctionRef<bool(const FString& Id)> Has)
{
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines);
	bool bAny = false;
	for (const FString& Each : Lines)
	{
		const FString Text = FClaireonPropertyText::CleanLine(Each).TrimStart();
		FNodeLine Line;
		FString Error;
		if (Text.IsEmpty() || Text.StartsWith(TEXT("del ")) || IsLink(Text) || IsOutLink(Text) || FClaireonPropertyText::IsAssignment(Text) || !ParseNodeLine(Text, Line, Error) || Line.Id.IsEmpty())
		{
			continue;
		}
		if (Line.Class.IsEmpty() || Has(Line.Id))
		{
			return false;
		}
		bAny = true;
	}
	return bAny;
}
