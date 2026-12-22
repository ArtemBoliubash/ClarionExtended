// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonCurveText.h"
#include "Tools/ClaireonSequenceScript.h"
#include "Curves/CurveBase.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/SimpleCurve.h"
#include "Engine/CurveTable.h"

FString FClaireonCurveText::KeyText(const FString& Value, const FRichCurveKey& Key, const ERichCurveTangentMode Plain, const double Scale)
{
	if (Key.InterpMode != RCIM_Cubic)
	{
		return Value + (Key.InterpMode == RCIM_Linear ? TEXT(" linear") : Key.InterpMode == RCIM_Constant ? TEXT(" constant") : TEXT(" none"));
	}
	FString Out = Value;
	if (Key.TangentMode == RCTM_User && Key.ArriveTangent == Key.LeaveTangent)
	{
		Out += FString::Printf(TEXT(" user %.7g"), Key.LeaveTangent * Scale);
	}
	else if (Key.TangentMode != Plain && Key.TangentMode != RCTM_Auto)
	{
		Out += FString::Printf(TEXT(" %s %.7g %.7g"), Key.TangentMode == RCTM_SmartAuto ? TEXT("smart") : TEXT("break"), Key.ArriveTangent * Scale, Key.LeaveTangent * Scale);
	}
	else if (Key.TangentMode != Plain)
	{
		Out += TEXT(" auto");
	}
	if (Key.TangentWeightMode != RCTWM_WeightedNone)
	{
		Out += FString::Printf(TEXT(" weight %s %.7g %.7g"), Key.TangentWeightMode == RCTWM_WeightedArrive ? TEXT("arrive") : Key.TangentWeightMode == RCTWM_WeightedLeave ? TEXT("leave") : TEXT("both"), Key.ArriveTangentWeight, Key.LeaveTangentWeight);
	}
	return Out;
}

bool FClaireonCurveText::ParseKey(const FString& Text, double& OutValue, FRichCurveKey& Out, const ERichCurveTangentMode Plain, FString& OutError, const double Scale)
{
	TArray<FString> Words;
	Text.ParseIntoArrayWS(Words);
	if (Words.IsEmpty() || !FClaireonSequenceScript::IsNumber(Words[0]))
	{
		OutError = FString::Printf(TEXT("value '%s' is not a number"), *Text);
		return false;
	}
	OutValue = FCString::Atod(*Words[0]);
	Out = FRichCurveKey(Out.Time, static_cast<float>(OutValue));
	Out.InterpMode = RCIM_Cubic;
	Out.TangentMode = Plain;
	const auto Slope = [&Words, Scale](int32 Index) { return Words.IsValidIndex(Index) ? static_cast<float>(FCString::Atod(*Words[Index]) / Scale) : 0.0f; };
	for (int32 Word = 1; Word < Words.Num(); ++Word)
	{
		const FString Mode = Words[Word].ToLower();
		if (Mode == TEXT("linear") || Mode == TEXT("constant") || Mode == TEXT("none"))
		{
			Out.InterpMode = Mode == TEXT("linear") ? RCIM_Linear : Mode == TEXT("constant") ? RCIM_Constant : RCIM_None;
			Out.TangentMode = RCTM_Auto;
		}
		else if (Mode == TEXT("auto"))
		{
			Out.TangentMode = RCTM_Auto;
		}
		else if (Mode == TEXT("user"))
		{
			Out.TangentMode = RCTM_User;
			Out.ArriveTangent = Out.LeaveTangent = Slope(++Word);
		}
		else if (Mode == TEXT("break") || Mode == TEXT("smart"))
		{
			Out.TangentMode = Mode == TEXT("break") ? RCTM_Break : RCTM_SmartAuto;
			Out.ArriveTangent = Slope(++Word);
			Out.LeaveTangent = Slope(++Word);
		}
		else if (Mode == TEXT("weight"))
		{
			const FString Side = Words.IsValidIndex(Word + 1) ? Words[Word + 1].ToLower() : FString();
			Out.TangentWeightMode = Side == TEXT("arrive") ? RCTWM_WeightedArrive : Side == TEXT("leave") ? RCTWM_WeightedLeave : RCTWM_WeightedBoth;
			Out.ArriveTangentWeight = Words.IsValidIndex(Word + 2) ? FCString::Atof(*Words[Word + 2]) : 0.0f;
			Out.LeaveTangentWeight = Words.IsValidIndex(Word + 3) ? FCString::Atof(*Words[Word + 3]) : 0.0f;
			Word += 3;
		}
		else
		{
			OutError = FString::Printf(TEXT("value '%s': '%s' is not one of linear, constant, auto, user <slope>, break <in> <out>"), *Text, *Words[Word]);
			return false;
		}
	}
	return true;
}

bool FClaireonCurveText::HasCurves(const UObject* Asset)
{
	return Asset && (Asset->IsA<UCurveTable>() || !Curves(Asset).IsEmpty());
}

TArray<FClaireonCurveText::FCurve> FClaireonCurveText::Curves(const UObject* Asset)
{
	TArray<FCurve> Out;
	if (const UCurveTable* Table = Cast<UCurveTable>(Asset))
	{
		for (const TPair<FName, FRealCurve*>& Row : Table->GetRowMap())
		{
			Out.Add({ Row.Key.ToString(), Row.Value, Table->GetCurveTableMode() != ECurveTableMode::SimpleCurves });
		}
		return Out;
	}
	UCurveBase* Base = const_cast<UCurveBase*>(Cast<UCurveBase>(Asset));
	const TArray<FRichCurveEditInfo> Infos = Base ? Base->GetCurves() : TArray<FRichCurveEditInfo>();
	for (const FRichCurveEditInfo& Info : Infos)
	{
		// The only curve of a float asset has the name of the asset
		Out.Add({ Infos.Num() > 1 ? Info.CurveName.ToString() : FString(), Info.CurveToEdit, true });
	}
	return Out;
}

FString FClaireonCurveText::Number(const float Value)
{
	const FString Out = FString::Printf(TEXT("%.7g"), Value);
	return Value == 0 ? TEXT("0") : FCString::Atof(*Out) == Value ? Out : FString::Printf(TEXT("%.9g"), Value);
}

TArray<FRichCurveKey> FClaireonCurveText::ReadKeys(const FCurve& Curve)
{
	if (Curve.bRich)
	{
		return static_cast<const FRichCurve*>(Curve.Curve)->GetConstRefOfKeys();
	}
	const FSimpleCurve* Simple = static_cast<const FSimpleCurve*>(Curve.Curve);
	TArray<FRichCurveKey> Out;
	for (const FSimpleCurveKey& Key : Simple->GetConstRefOfKeys())
	{
		Out.Emplace_GetRef(Key.Time, Key.Value).InterpMode = Simple->GetKeyInterpMode();
	}
	return Out;
}

void FClaireonCurveText::StoreKeys(const FCurve& Curve, const TArray<FRichCurveKey>& Keys)
{
	if (Curve.bRich)
	{
		static_cast<FRichCurve*>(Curve.Curve)->SetKeys(Keys);
		return;
	}
	FSimpleCurve* Simple = static_cast<FSimpleCurve*>(Curve.Curve);
	TArray<FSimpleCurveKey> Plain;
	for (const FRichCurveKey& Key : Keys)
	{
		Plain.Emplace(Key.Time, Key.Value);
		Simple->SetKeyInterpMode(Key.InterpMode.GetValue());
	}
	Simple->SetKeys(Plain);
}

FString FClaireonCurveText::KeysText(const FCurve& Curve)
{
	TArray<FString> Out;
	const TArray<FRichCurveKey> Keys = ReadKeys(Curve);
	for (int32 Index = 0; Index < Keys.Num(); ++Index)
	{
		const FRichCurveKey& Key = Keys[Index];
		Out.Add(Number(Key.Time) + TEXT(": ") + KeyText(Number(Key.Value), Key, RCTM_Auto));
	}
	return FString::Join(Out, TEXT(" | "));
}

FString FClaireonCurveText::InfinityText(const FRealCurve& Curve)
{
	const UEnum* Enum = StaticEnum<ERichCurveExtrapolation>();
	return (Enum->GetNameStringByValue(Curve.PreInfinityExtrap) + TEXT(", ") + Enum->GetNameStringByValue(Curve.PostInfinityExtrap)).Replace(TEXT("RCCE_"), TEXT(""));
}

bool FClaireonCurveText::ParseInfinity(const FString& Text, FRealCurve& Curve, FString& OutError)
{
	const UEnum* Enum = StaticEnum<ERichCurveExtrapolation>();
	FString Before;
	FString After;
	Text.Split(TEXT(","), &Before, &After);
	const int64 First = Enum->GetValueByNameString(TEXT("RCCE_") + Before.TrimStartAndEnd());
	const int64 Second = Enum->GetValueByNameString(TEXT("RCCE_") + After.TrimStartAndEnd());
	if (First == INDEX_NONE || Second == INDEX_NONE)
	{
		OutError = TEXT("value of Infinity is what comes before and after the keys, like 'Constant, Cycle'. One of Cycle, CycleWithOffset, Oscillate, Linear, Constant, None");
		return false;
	}
	Curve.PreInfinityExtrap = static_cast<ERichCurveExtrapolation>(First);
	Curve.PostInfinityExtrap = static_cast<ERichCurveExtrapolation>(Second);
	return true;
}

FString FClaireonCurveText::Write(const UObject* Asset, const FString& Filter)
{
	FString Out;
	for (const FCurve& Curve : Curves(Asset))
	{
		if (!Filter.IsEmpty() && !Curve.Name.Contains(Filter))
		{
			continue;
		}
		const FString Suffix = Curve.Name.IsEmpty() ? FString() : TEXT(".") + Curve.Name;
		const FString Keys = KeysText(Curve);
		// A new color curve has keys, no keys is a value there
		if (!Keys.IsEmpty() || Asset->IsA<UCurveTable>() || Asset->IsA<UCurveLinearColor>())
		{
			Out += FString::Printf(TEXT("Keys%s = %s\n"), *Suffix, *Keys);
		}
		if (Curve.Curve->GetDefaultValue() != MAX_flt)
		{
			Out += FString::Printf(TEXT("Default%s = %s\n"), *Suffix, *Number(Curve.Curve->GetDefaultValue()));
		}
		const FString Infinity = InfinityText(*Curve.Curve);
		if (Infinity != TEXT("Constant, Constant"))
		{
			Out += FString::Printf(TEXT("Infinity%s = %s\n"), *Suffix, *Infinity);
		}
	}
	return Out;
}

bool FClaireonCurveText::IsCurveLine(const FString& Line)
{
	FString Name = Line.StartsWith(TEXT("del ")) ? Line.Mid(4).TrimStart() : Line;
	int32 End = 0;
	while (End < Name.Len() && FChar::IsAlnum(Name[End]))
	{
		++End;
	}
	Name.LeftInline(End);
	return Name == TEXT("Keys") || Name == TEXT("Default") || Name == TEXT("Infinity");
}

bool FClaireonCurveText::Run(UObject* Asset, const FString& Line, FString& OutError)
{
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Target = bDelete ? Line.Mid(4).TrimStartAndEnd() : Line;
	FString Value;
	bool bAdd = false;
	if (!bDelete)
	{
		if (!Line.Split(TEXT("="), &Target, &Value))
		{
			OutError = FString::Printf(TEXT("'%s' is not 'Keys = time: value | time: value'"), *Line);
			return false;
		}
		bAdd = Target.RemoveFromEnd(TEXT("+"));
		Target.TrimEndInline();
		Value.TrimStartAndEndInline();
	}
	FString Time;
	if (bDelete && Target.EndsWith(TEXT("]")))
	{
		Target.LeftChopInline(1);
		Target.Split(TEXT("["), &Target, &Time, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	}
	FString Kind = Target;
	FString Name;
	Target.Split(TEXT("."), &Kind, &Name);

	UCurveTable* Table = Cast<UCurveTable>(Asset);
	TArray<FCurve> All = Curves(Asset);
	const FCurve* Found = All.FindByPredicate([&Name](const FCurve& Curve) { return Curve.Name.Equals(Name, ESearchCase::IgnoreCase); });
	if (bDelete && Time.IsEmpty() && (!Table || Kind != TEXT("Keys")))
	{
		OutError = TEXT("a key is removed with 'del Keys.Name[time]'");
		return false;
	}
	if (!Found && Table && !bDelete && Kind == TEXT("Keys") && !Name.IsEmpty())
	{
		const FName Row(*Name);
		FCurve New = { Name, nullptr, Table->GetCurveTableMode() != ECurveTableMode::SimpleCurves };
		New.Curve = New.bRich ? static_cast<FRealCurve*>(&Table->AddRichCurve(Row)) : &Table->AddSimpleCurve(Row);
		Found = &All.Add_GetRef(New);
	}
	if (!Found)
	{
		TArray<FString> Names;
		for (const FCurve& Curve : All)
		{
			Names.Add(Curve.Name.IsEmpty() ? TEXT("(no name, write 'Keys =')") : Curve.Name);
		}
		OutError = FString::Printf(TEXT("no curve '%s'. Curves: %s"), *Name, *FString::Join(Names, TEXT(", ")));
		return false;
	}
	if (bDelete && Time.IsEmpty())
	{
		FName Row(*Found->Name);
		Table->DeleteRow(Row);
		return true;
	}
	if (bDelete)
	{
		TArray<FRichCurveKey> Keys = ReadKeys(*Found);
		const float At = FCString::Atof(*Time);
		if (Keys.RemoveAll([At](const FRichCurveKey& Key) { return FMath::IsNearlyEqual(Key.Time, At, UE_KINDA_SMALL_NUMBER); }) == 0)
		{
			OutError = FString::Printf(TEXT("no key at %s. Keys: %s"), *Time, *KeysText(*Found));
			return false;
		}
		StoreKeys(*Found, Keys);
		return true;
	}
	if (Kind == TEXT("Infinity"))
	{
		return ParseInfinity(Value, *Found->Curve, OutError);
	}
	if (Kind == TEXT("Default"))
	{
		if (Value != TEXT("None") && !FClaireonSequenceScript::IsNumber(Value))
		{
			OutError = FString::Printf(TEXT("value '%s' is not a number or None"), *Value);
			return false;
		}
		Found->Curve->SetDefaultValue(Value == TEXT("None") ? MAX_flt : FCString::Atof(*Value));
		return true;
	}
	return RunKeys(*Found, Value, bAdd, OutError);
}

bool FClaireonCurveText::RunKeys(const FCurve& Curve, const FString& Text, const bool bAdd, FString& OutError)
{
	if (!bAdd && Text == KeysText(Curve))
	{
		return true;
	}
	TArray<FRichCurveKey> Keys = bAdd ? ReadKeys(Curve) : TArray<FRichCurveKey>();
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT("|"));
	for (const FString& Part : Parts)
	{
		FString Time;
		FString Value;
		FRichCurveKey Key;
		double Number = 0.0;
		if (!Part.Split(TEXT(":"), &Time, &Value) || !FClaireonSequenceScript::IsNumber(Time.TrimStartAndEnd()))
		{
			OutError = FString::Printf(TEXT("value '%s' is not a key, write 'time: value' with ' | ' between keys"), *Part.TrimStartAndEnd());
			return false;
		}
		if (!ParseKey(Value.TrimStartAndEnd(), Number, Key, RCTM_Auto, OutError))
		{
			return false;
		}
		if (!Curve.bRich && Key.InterpMode == RCIM_Cubic)
		{
			OutError = FString::Printf(TEXT("value '%s': this table has simple curves, a key is linear or constant"), *Part.TrimStartAndEnd());
			return false;
		}
		Key.Time = FCString::Atof(*Time);
		// Old curves can have two keys at one time, only an added key takes the place of another
		const int32 Same = bAdd ? Keys.IndexOfByPredicate([&Key](const FRichCurveKey& Other) { return FMath::IsNearlyEqual(Other.Time, Key.Time, UE_KINDA_SMALL_NUMBER); }) : INDEX_NONE;
		if (Same != INDEX_NONE)
		{
			Keys[Same] = Key;
			continue;
		}
		int32 Index = Keys.Num();
		while (Index > 0 && Keys[Index - 1].Time > Key.Time)
		{
			--Index;
		}
		Keys.Insert(Key, Index);
	}
	StoreKeys(Curve, Keys);
	return true;
}
