// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

struct FImage;

/** Makes textures from lines like 'height = noise(8, 5)' */
class FClaireonTextureScript
{
public:
	/** An image with 1 to 4 channels or one value for all its pixels */
	struct FValue
	{
		int32 Channels = 1;
		TArray<float> Data;

		bool IsConstant() const { return Data.Num() == Channels; }

		float At(const int32 Pixel, const int32 Channel) const
		{
			// A grey value counts for every channel, a missing alpha is opaque
			return Channels == 1 ? Data[IsConstant() ? 0 : Pixel] : Channel < Channels ? Data[(IsConstant() ? 0 : Pixel * Channels) + Channel] : 1.0f;
		}
	};

	/** What a line with a path makes */
	struct FOutput
	{
		FString Path;
		FString Kind;
		FValue Value;
	};

	bool Run(const FString& Script, FString& OutError);

	/** Names of the functions with their parameters */
	static FString Help();

	int32 Width = 1024;
	int32 Height = 1024;
	int32 FramesX = 1;
	int32 FramesY = 1;
	TArray<FOutput> Outputs;

private:
	struct FFunction
	{
		const TCHAR* Parameters;
		TFunction<bool(FClaireonTextureScript&, TArray<FValue>&, FValue&)> Body;
	};

	static const TMap<FString, FFunction>& Functions();

	bool RunFrame(const TArray<FString>& Lines, int32 Frame, FString& OutError);

	bool ParseSum(FValue& Out);
	bool ParseProduct(FValue& Out);
	bool ParsePower(FValue& Out);
	bool ParseUnary(FValue& Out);
	bool ParseAtom(FValue& Out);
	bool ParseCall(const FString& Name, FValue& Out);
	bool Swizzle(FValue& Value, const FString& Letters);
	void SkipSpace();
	bool Take(TCHAR Sign);
	FString TakeName();
	bool Fail(const FString& Text);

	FValue Constant(float Value) const;

	/** Runs for every pixel at once, the result is constant when all sources are */
	FValue Map(int32 Channels, const TArray<const FValue*>& Sources, TFunctionRef<float(int32, int32)> Body) const;

	/** Value between pixels, the image goes on over its border */
	float Sample(const FValue& Value, float U, float V, int32 Channel) const;

	bool Binary(TCHAR Sign, const FValue& A, const FValue& B, FValue& Out) const;

	FValue Blur(const FValue& Value, float Radius) const;
	bool Load(const FString& Path, FValue& Out);

	static uint32 Hash(int32 X, int32 Y, int32 Z, uint32 Seed);
	static float Random(int32 X, int32 Y, uint32 Seed);
	static float Perlin(float X, float Y, float Z, int32 Period, int32 PeriodZ, uint32 Seed);
	static float Noise(float U, float V, int32 Cells, int32 Octaves, uint32 Seed, float Phase, bool bRidged);

	/** Distances to the nearest point and to the border of its cell, and the random value of the cell */
	static FVector3f Voronoi(float U, float V, int32 Cells, uint32 Seed);

	/** Size of one frame */
	int32 SizeX = 0;
	int32 SizeY = 0;

	TMap<FString, FValue> Names;
	FString Text;
	int32 At = 0;
	FString Strings;
	FString Error;
};
