// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Curves/RichCurve.h"

/** Curve assets and Curve Tables as 'Keys.Name = time: value | time: value' lines */
class FClaireonCurveText
{
public:
	/** Value and interpolation of a key. Plain is the tangent mode that is not written, slopes are multiplied with Scale */
	static FString KeyText(const FString& Value, const FRichCurveKey& Key, ERichCurveTangentMode Plain, double Scale = 1.0);
	static bool ParseKey(const FString& Text, double& OutValue, FRichCurveKey& Out, ERichCurveTangentMode Plain, FString& OutError, double Scale = 1.0);

	static bool HasCurves(const UObject* Asset);
	/** Filter keeps only the curves that have this text in their name */
	static FString Write(const UObject* Asset, const FString& Filter);
	/** Whether the line is about keys and not about a property */
	static bool IsCurveLine(const FString& Line);
	static bool Run(UObject* Asset, const FString& Line, FString& OutError);

private:
	struct FCurve
	{
		FString Name;
		FRealCurve* Curve = nullptr;
		bool bRich = true;
	};

	static TArray<FCurve> Curves(const UObject* Asset);
	static TArray<FRichCurveKey> ReadKeys(const FCurve& Curve);
	static void StoreKeys(const FCurve& Curve, const TArray<FRichCurveKey>& Keys);
	static FString KeysText(const FCurve& Curve);
	static bool RunKeys(const FCurve& Curve, const FString& Text, bool bAdd, FString& OutError);
	static FString InfinityText(const FRealCurve& Curve);
	static bool ParseInfinity(const FString& Text, FRealCurve& Curve, FString& OutError);
	/** The shortest text that gives the same float */
	static FString Number(float Value);
};
