// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTextureScript.h"
#include "Tools/ClaireonImageModel.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"

uint32 FClaireonTextureScript::Hash(const int32 X, const int32 Y, const int32 Z, const uint32 Seed)
{
	uint32 Value = static_cast<uint32>(X) * 0x8da6b343u ^ static_cast<uint32>(Y) * 0xd8163841u ^ static_cast<uint32>(Z) * 0xcb1ab31fu ^ Seed * 0x9e3779b9u;
	Value = (Value ^ (Value >> 16)) * 0x7feb352du;
	Value = (Value ^ (Value >> 15)) * 0x846ca68bu;
	return Value ^ (Value >> 16);
}

float FClaireonTextureScript::Random(const int32 X, const int32 Y, const uint32 Seed)
{
	return (Hash(X, Y, 0, Seed) & 0xffffff) / 16777216.0f;
}

float FClaireonTextureScript::Perlin(const float X, const float Y, const float Z, const int32 Period, const int32 PeriodZ, const uint32 Seed)
{
	const int32 X0 = FMath::FloorToInt(X);
	const int32 Y0 = FMath::FloorToInt(Y);
	const int32 Z0 = FMath::FloorToInt(Z);
	const float Fx = X - X0;
	const float Fy = Y - Y0;
	const float Fz = Z - Z0;
	const auto Fade = [](const float T) { return T * T * T * (T * (T * 6.0f - 15.0f) + 10.0f); };
	const auto Wrap = [](const int32 Index, const int32 Count) { return (Index % Count + Count) % Count; };
	const auto Corner = [&](const int32 Dx, const int32 Dy, const int32 Dz)
	{
		const uint32 Turn = Hash(Wrap(X0 + Dx, Period), Wrap(Y0 + Dy, Period), Wrap(Z0 + Dz, PeriodZ), Seed) & 15;
		const float Px = Fx - Dx;
		const float Py = Fy - Dy;
		const float Pz = Fz - Dz;
		const float A = Turn < 8 ? Px : Py;
		const float B = Turn < 4 ? Py : Turn == 12 || Turn == 14 ? Px : Pz;
		return (Turn & 1 ? -A : A) + (Turn & 2 ? -B : B);
	};
	const float U = Fade(Fx);
	const float V = Fade(Fy);
	const float W = Fade(Fz);
	const float Near = FMath::Lerp(FMath::Lerp(Corner(0, 0, 0), Corner(1, 0, 0), U), FMath::Lerp(Corner(0, 1, 0), Corner(1, 1, 0), U), V);
	const float Far = FMath::Lerp(FMath::Lerp(Corner(0, 0, 1), Corner(1, 0, 1), U), FMath::Lerp(Corner(0, 1, 1), Corner(1, 1, 1), U), V);
	return FMath::Lerp(Near, Far, W);
}

float FClaireonTextureScript::Noise(const float U, const float V, const int32 Cells, const int32 Octaves, const uint32 Seed, const float Phase, const bool bRidged)
{
	float Sum = 0.0f;
	float Total = 0.0f;
	float Weight = 1.0f;
	int32 Period = Cells;
	int32 PeriodZ = 3;
	for (int32 Octave = 0; Octave < Octaves; ++Octave)
	{
		// The third axis comes back to its start when the phase reaches 1
		const float Value = Perlin(U * Period, V * Period, Phase * PeriodZ + 0.37f, Period, PeriodZ, Seed + Octave * 101);
		Sum += Weight * (bRidged ? FMath::Square(1.0f - FMath::Min(1.0f, FMath::Abs(Value) * 1.6f)) : FMath::Clamp(Value * 0.75f + 0.5f, 0.0f, 1.0f));
		Total += Weight;
		Weight *= 0.5f;
		Period *= 2;
		PeriodZ *= 2;
	}
	return Sum / Total;
}

FVector3f FClaireonTextureScript::Voronoi(const float U, const float V, const int32 Cells, const uint32 Seed)
{
	const float X = U * Cells;
	const float Y = V * Cells;
	const int32 X0 = FMath::FloorToInt(X);
	const int32 Y0 = FMath::FloorToInt(Y);
	const auto Wrap = [Cells](const int32 Index) { return (Index % Cells + Cells) % Cells; };
	const auto Point = [&](const int32 Cx, const int32 Cy)
	{
		return FVector2f(Cx + Random(Wrap(Cx), Wrap(Cy), Seed) - X, Cy + Random(Wrap(Cx), Wrap(Cy), Seed + 7919) - Y);
	};
	FVector2f Best(9.0f, 9.0f);
	FIntPoint Cell(X0, Y0);
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const FVector2f To = Point(X0 + Dx, Y0 + Dy);
			if (To.SizeSquared() < Best.SizeSquared())
			{
				Best = To;
				Cell = FIntPoint(X0 + Dx, Y0 + Dy);
			}
		}
	}
	float Border = 9.0f;
	for (int32 Dy = -2; Dy <= 2; ++Dy)
	{
		for (int32 Dx = -2; Dx <= 2; ++Dx)
		{
			const FVector2f To = Point(Cell.X + Dx, Cell.Y + Dy);
			const FVector2f Across = To - Best;
			if (Across.SizeSquared() > 0.0001f)
			{
				Border = FMath::Min(Border, FVector2f::DotProduct((To + Best) * 0.5f, Across.GetSafeNormal()));
			}
		}
	}
	return FVector3f(Best.Size(), Border, Random(Wrap(Cell.X), Wrap(Cell.Y), Seed + 104729));
}

FClaireonTextureScript::FValue FClaireonTextureScript::Constant(const float Value) const
{
	FValue Out;
	Out.Data = {Value};
	return Out;
}

FClaireonTextureScript::FValue FClaireonTextureScript::Map(const int32 Channels, const TArray<const FValue*>& Sources, TFunctionRef<float(int32, int32)> Body) const
{
	FValue Out;
	Out.Channels = Channels;
	const bool bConstant = Sources.Num() > 0 && !Sources.ContainsByPredicate([](const FValue* Source) { return !Source->IsConstant(); });
	const int32 Rows = bConstant ? 1 : SizeY;
	const int32 Columns = bConstant ? 1 : SizeX;
	Out.Data.SetNumUninitialized(Rows * Columns * Channels);
	ParallelFor(Rows, [&](const int32 Row)
	{
		for (int32 Pixel = Row * Columns; Pixel < (Row + 1) * Columns; ++Pixel)
		{
			for (int32 Channel = 0; Channel < Channels; ++Channel)
			{
				Out.Data[Pixel * Channels + Channel] = Body(Pixel, Channel);
			}
		}
	});
	return Out;
}

float FClaireonTextureScript::Sample(const FValue& Value, const float U, const float V, const int32 Channel) const
{
	if (Value.IsConstant())
	{
		return Value.At(0, Channel);
	}
	const float X = (U - FMath::FloorToFloat(U)) * SizeX - 0.5f;
	const float Y = (V - FMath::FloorToFloat(V)) * SizeY - 0.5f;
	const int32 X0 = FMath::FloorToInt(X);
	const int32 Y0 = FMath::FloorToInt(Y);
	const auto Pick = [&](const int32 Px, const int32 Py)
	{
		return Value.At((Py + SizeY) % SizeY * SizeX + (Px + SizeX) % SizeX, Channel);
	};
	return FMath::Lerp(FMath::Lerp(Pick(X0, Y0), Pick(X0 + 1, Y0), X - X0), FMath::Lerp(Pick(X0, Y0 + 1), Pick(X0 + 1, Y0 + 1), X - X0), Y - Y0);
}

FClaireonTextureScript::FValue FClaireonTextureScript::Blur(const FValue& Value, const float Radius) const
{
	if (Value.IsConstant() || Radius <= 0.0f)
	{
		return Value;
	}
	// Three box passes are close to a gauss curve
	FValue From = Value;
	for (int32 Pass = 0; Pass < 6; ++Pass)
	{
		const bool bAcross = Pass % 2 == 0;
		const int32 Length = bAcross ? SizeX : SizeY;
		const int32 Reach = FMath::Clamp(FMath::RoundToInt(Radius * SizeX * 0.58f), 1, Length / 2 - 1);
		FValue To = From;
		ParallelFor(bAcross ? SizeY : SizeX, [&](const int32 Line)
		{
			const auto Index = [&](const int32 Step) { return bAcross ? Line * SizeX + (Step + Length) % Length : (Step + Length) % Length * SizeX + Line; };
			for (int32 Channel = 0; Channel < From.Channels; ++Channel)
			{
				double Sum = 0.0;
				for (int32 Step = -Reach; Step <= Reach; ++Step)
				{
					Sum += From.At(Index(Step), Channel);
				}
				for (int32 Step = 0; Step < Length; ++Step)
				{
					To.Data[Index(Step) * From.Channels + Channel] = Sum / (Reach * 2 + 1);
					Sum += From.At(Index(Step + Reach + 1), Channel) - From.At(Index(Step - Reach), Channel);
				}
			}
		});
		From = MoveTemp(To);
	}
	return From;
}

bool FClaireonTextureScript::Load(const FString& Path, FValue& Out)
{
	FImage Image;
	if (Path.StartsWith(TEXT("/")) && !FPaths::FileExists(Path))
	{
		UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Texture || !FImageUtils::GetTexture2DSourceImage(Texture, Image))
		{
			return Fail(FString::Printf(TEXT("there is no texture '%s' with a source"), *Path));
		}
	}
	else if (!FImageUtils::LoadImage(*Path, Image))
	{
		return Fail(FString::Printf(TEXT("cannot read the image '%s'"), *Path));
	}
	const bool bGrey = ERawImageFormat::NumChannels(Image.Format) == 1;
	const bool bLinear = Image.GammaSpace == EGammaSpace::Linear;
	FImage Small;
	FImageCore::ResizeImageAllocDest(Image, Small, SizeX, SizeY, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	const TArrayView64<FLinearColor> Pixels = Small.AsRGBA32F();
	// All math works on the values an artist sees
	Out = Map(bGrey ? 1 : 4, {}, [&](const int32 Pixel, const int32 Channel)
	{
		const float Value = Pixels[Pixel].Component(Channel);
		return bLinear || Channel == 3 ? Value : FMath::Pow(FMath::Max(Value, 0.0f), 1.0f / 2.2f);
	});
	return true;
}

const TMap<FString, FClaireonTextureScript::FFunction>& FClaireonTextureScript::Functions()
{
	using FThis = FClaireonTextureScript;
	using FArgs = TArray<FValue>;
	const static auto Pixelwise = [](const TCHAR* Parameters, float (*Body)(const float*))
	{
		return FFunction{Parameters, [Body](FThis& This, FArgs& Args, FValue& Out)
		{
			TArray<const FValue*> Sources;
			int32 Channels = 1;
			for (const FValue& Arg : Args)
			{
				Sources.Add(&Arg);
				Channels = FMath::Max(Channels, Arg.Channels);
			}
			Out = This.Map(Channels, Sources, [&](const int32 Pixel, const int32 Channel)
			{
				float Values[8] = {};
				for (int32 Index = 0; Index < Args.Num(); ++Index)
				{
					Values[Index] = Args[Index].At(Pixel, Channel);
				}
				return Body(Values);
			});
			return true;
		}};
	};
	// Body gets the place of the pixel and the arguments
	const static auto Place = [](const TCHAR* Parameters, float (*Body)(float, float, const FArgs&, int32))
	{
		return FFunction{Parameters, [Body](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Map(1, {}, [&](const int32 Pixel, int32)
			{
				return Body((Pixel % This.SizeX + 0.5f) / This.SizeX, (Pixel / This.SizeX + 0.5f) / This.SizeY, Args, Pixel);
			});
			return true;
		}};
	};
	const static auto Cells = [](const FArgs& Args, const int32 Index, const int32 Pixel) { return FMath::Clamp(FMath::RoundToInt(Args[Index].At(Pixel, 0)), 1, 4096); };
	const static auto Edge = [](const float Distance, const float Soft) { return FMath::SmoothStep(-FMath::Max(Soft, 0.0005f), FMath::Max(Soft, 0.0005f), Distance); };
	const static auto Brick = [](const float U, const float V, const FArgs& Args, const int32 Pixel, const float Shift)
	{
		const int32 Columns = Cells(Args, 0, Pixel);
		const int32 Rows = Cells(Args, 1, Pixel);
		const float Y = V * Rows;
		const int32 Row = FMath::FloorToInt(Y);
		const float X = U * Columns + (Row % 2) * Shift;
		return FVector4f(FMath::Frac(X) * Rows / Columns, Y - Row, (FMath::FloorToInt(X) + Columns) % Columns, Row);
	};

	const static TMap<FString, FFunction> Table = {
		// Patterns
		{TEXT("noise"), Place(TEXT("cells, octaves=4, seed=0, phase=0"), [](float U, float V, const FArgs& A, int32 P) { return Noise(U, V, Cells(A, 0, P), FMath::Clamp(Cells(A, 1, P), 1, 12), A[2].At(P, 0), A[3].At(P, 0), false); })},
		{TEXT("ridged"), Place(TEXT("cells, octaves=4, seed=0, phase=0"), [](float U, float V, const FArgs& A, int32 P) { return Noise(U, V, Cells(A, 0, P), FMath::Clamp(Cells(A, 1, P), 1, 12), A[2].At(P, 0), A[3].At(P, 0), true); })},
		{TEXT("voronoi"), Place(TEXT("cells, seed=0"), [](float U, float V, const FArgs& A, int32 P) { return Voronoi(U, V, Cells(A, 0, P), A[1].At(P, 0)).X; })},
		{TEXT("cracks"), Place(TEXT("cells, seed=0"), [](float U, float V, const FArgs& A, int32 P) { return Voronoi(U, V, Cells(A, 0, P), A[1].At(P, 0)).Y; })},
		{TEXT("cells"), Place(TEXT("cells, seed=0"), [](float U, float V, const FArgs& A, int32 P) { return Voronoi(U, V, Cells(A, 0, P), A[1].At(P, 0)).Z; })},
		{TEXT("white"), Place(TEXT("seed=0"), [](float U, float V, const FArgs& A, int32 P) { return Random(P, 1, A[0].At(P, 0)); })},
		{TEXT("checker"), Place(TEXT("cells"), [](float U, float V, const FArgs& A, int32 P) { return (FMath::FloorToInt(U * Cells(A, 0, P)) + FMath::FloorToInt(V * Cells(A, 0, P))) % 2 ? 1.0f : 0.0f; })},
		{TEXT("bricks"), Place(TEXT("columns, rows, gap=0.06, soft=0.03, shift=0.5"), [](float U, float V, const FArgs& A, int32 P)
		{
			const FVector4f At = Brick(U, V, A, P, A[4].At(P, 0));
			const float Wide = static_cast<float>(Cells(A, 1, P)) / Cells(A, 0, P);
			const float Inside = FMath::Min(FMath::Min(At.X, Wide - At.X), FMath::Min(At.Y, 1.0f - At.Y)) - A[2].At(P, 0) * 0.5f;
			return FMath::SmoothStep(0.0f, FMath::Max(A[3].At(P, 0), 0.0005f), Inside);
		})},
		{TEXT("brick_id"), Place(TEXT("columns, rows, seed=0, shift=0.5"), [](float U, float V, const FArgs& A, int32 P)
		{
			const FVector4f At = Brick(U, V, A, P, A[3].At(P, 0));
			return Random(At.Z, At.W, A[2].At(P, 0));
		})},
		{TEXT("circle"), Place(TEXT("x=0.5, y=0.5, radius=0.4, soft=0.01"), [](float U, float V, const FArgs& A, int32 P) { return Edge(A[2].At(P, 0) - FVector2f(U - A[0].At(P, 0), V - A[1].At(P, 0)).Size(), A[3].At(P, 0)); })},
		{TEXT("ring"), Place(TEXT("x=0.5, y=0.5, radius=0.4, width=0.05, soft=0.01"), [](float U, float V, const FArgs& A, int32 P) { return Edge(A[3].At(P, 0) * 0.5f - FMath::Abs(A[2].At(P, 0) - FVector2f(U - A[0].At(P, 0), V - A[1].At(P, 0)).Size()), A[4].At(P, 0)); })},
		{TEXT("box"), Place(TEXT("x=0.5, y=0.5, width=0.5, height=0.5, soft=0.01"), [](float U, float V, const FArgs& A, int32 P) { return Edge(FMath::Min(A[2].At(P, 0) * 0.5f - FMath::Abs(U - A[0].At(P, 0)), A[3].At(P, 0) * 0.5f - FMath::Abs(V - A[1].At(P, 0))), A[4].At(P, 0)); })},
		{TEXT("scratches"), {TEXT("count=100, length=0.2, seed=0, turn=1"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Map(1, {}, [](int32, int32) { return 0.0f; });
			const uint32 Seed = Args[2].At(0, 0);
			for (int32 Index = 0; Index < FMath::Clamp(FMath::RoundToInt(Args[0].At(0, 0)), 0, 20000); ++Index)
			{
				const float Angle = (Random(Index, 0, Seed) - 0.5f) * UE_PI * 2.0f * Args[3].At(0, 0);
				const int32 Steps = FMath::CeilToInt(Args[1].At(0, 0) * This.SizeX * (0.3f + 0.7f * Random(Index, 1, Seed)));
				const float Strength = 0.3f + 0.7f * Random(Index, 2, Seed);
				FVector2f At(Random(Index, 3, Seed) * This.SizeX, Random(Index, 4, Seed) * This.SizeY);
				const FVector2f Step(FMath::Cos(Angle), FMath::Sin(Angle));
				for (int32 Count = 0; Count < Steps; ++Count, At += Step)
				{
					const FIntPoint Pixel(FMath::FloorToInt(At.X), FMath::FloorToInt(At.Y));
					const float Fade = Strength * FMath::Sin(UE_PI * (Count + 0.5f) / Steps);
					for (int32 Corner = 0; Corner < 4; ++Corner)
					{
						const FIntPoint Near(Pixel.X + Corner % 2, Pixel.Y + Corner / 2);
						const float Cover = (1.0f - FMath::Abs(At.X - Near.X)) * (1.0f - FMath::Abs(At.Y - Near.Y));
						float& Value = Out.Data[(Near.Y % This.SizeY + This.SizeY) % This.SizeY * This.SizeX + (Near.X % This.SizeX + This.SizeX) % This.SizeX];
						Value = FMath::Max(Value, Fade * Cover);
					}
				}
			}
			return true;
		}}},

		// Math
		{TEXT("min"), Pixelwise(TEXT("a, b"), [](const float* A) { return FMath::Min(A[0], A[1]); })},
		{TEXT("max"), Pixelwise(TEXT("a, b"), [](const float* A) { return FMath::Max(A[0], A[1]); })},
		{TEXT("abs"), Pixelwise(TEXT("a"), [](const float* A) { return FMath::Abs(A[0]); })},
		{TEXT("sqrt"), Pixelwise(TEXT("a"), [](const float* A) { return FMath::Sqrt(FMath::Max(A[0], 0.0f)); })},
		{TEXT("pow"), Pixelwise(TEXT("a, b"), [](const float* A) { return FMath::Pow(FMath::Max(A[0], 0.0f), A[1]); })},
		{TEXT("sin"), Pixelwise(TEXT("a"), [](const float* A) { return FMath::Sin(A[0]); })},
		{TEXT("cos"), Pixelwise(TEXT("a"), [](const float* A) { return FMath::Cos(A[0]); })},
		{TEXT("fract"), Pixelwise(TEXT("a"), [](const float* A) { return FMath::Frac(A[0]); })},
		{TEXT("floor"), Pixelwise(TEXT("a"), [](const float* A) { return FMath::FloorToFloat(A[0]); })},
		{TEXT("step"), Pixelwise(TEXT("edge, a"), [](const float* A) { return A[1] >= A[0] ? 1.0f : 0.0f; })},
		{TEXT("smoothstep"), Pixelwise(TEXT("low, high, a"), [](const float* A) { return A[0] <= A[1] ? FMath::SmoothStep(A[0], A[1], A[2]) : 1.0f - FMath::SmoothStep(A[1], A[0], A[2]); })},
		{TEXT("clamp"), Pixelwise(TEXT("a, low=0, high=1"), [](const float* A) { return FMath::Clamp(A[0], A[1], A[2]); })},
		{TEXT("lerp"), Pixelwise(TEXT("a, b, t"), [](const float* A) { return FMath::Lerp(A[0], A[1], A[2]); })},
		{TEXT("invert"), Pixelwise(TEXT("a"), [](const float* A) { return 1.0f - A[0]; })},
		{TEXT("contrast"), Pixelwise(TEXT("a, amount"), [](const float* A) { return FMath::Clamp((A[0] - 0.5f) * A[1] + 0.5f, 0.0f, 1.0f); })},
		{TEXT("screen"), Pixelwise(TEXT("a, b"), [](const float* A) { return 1.0f - (1.0f - A[0]) * (1.0f - A[1]); })},
		{TEXT("overlay"), Pixelwise(TEXT("a, b"), [](const float* A) { return A[0] < 0.5f ? 2.0f * A[0] * A[1] : 1.0f - 2.0f * (1.0f - A[0]) * (1.0f - A[1]); })},
		{TEXT("levels"), {TEXT("a, low=0, high=1"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			const float Low = FMath::Min(Args[0].Data);
			const float Range = FMath::Max(FMath::Max(Args[0].Data) - Low, 0.00001f);
			Out = This.Map(Args[0].Channels, {&Args[0]}, [&](const int32 Pixel, const int32 Channel) { return FMath::Lerp(Args[1].At(0, 0), Args[2].At(0, 0), (Args[0].At(Pixel, Channel) - Low) / Range); });
			return true;
		}}},

		// Colors
		{TEXT("rgb"), {TEXT("r, g, b"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Map(3, {&Args[0], &Args[1], &Args[2]}, [&](const int32 Pixel, const int32 Channel) { return Args[Channel].At(Pixel, 0); });
			return true;
		}}},
		{TEXT("alpha"), {TEXT("color, a"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Map(4, {&Args[0], &Args[1]}, [&](const int32 Pixel, const int32 Channel) { return Channel == 3 ? Args[1].At(Pixel, 0) : Args[0].At(Pixel, Channel); });
			return true;
		}}},
		{TEXT("grey"), {TEXT("color"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Map(1, {&Args[0]}, [&](const int32 Pixel, int32) { return Args[0].At(Pixel, 0) * 0.3f + Args[0].At(Pixel, 1) * 0.59f + Args[0].At(Pixel, 2) * 0.11f; });
			return true;
		}}},
		{TEXT("hsv"), {TEXT("color, hue=0, saturation=1, value=1"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			const int32 Channels = FMath::Max(Args[0].Channels, 3);
			Out = This.Map(Channels, {&Args[0], &Args[1], &Args[2], &Args[3]}, [&](const int32 Pixel, const int32 Channel)
			{
				if (Channel == 3)
				{
					return Args[0].At(Pixel, 3);
				}
				FLinearColor Color = FLinearColor(Args[0].At(Pixel, 0), Args[0].At(Pixel, 1), Args[0].At(Pixel, 2)).LinearRGBToHSV();
				Color.R = FMath::Fmod(Color.R + Args[1].At(Pixel, 0) + 720.0f, 360.0f);
				Color.G = FMath::Clamp(Color.G * Args[2].At(Pixel, 0), 0.0f, 1.0f);
				Color.B *= Args[3].At(Pixel, 0);
				return Color.HSVToLinearRGB().Component(Channel);
			});
			return true;
		}}},

		// Changes of a whole image
		{TEXT("blur"), {TEXT("a, radius=0.01"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Blur(Args[0], Args[1].At(0, 0));
			return true;
		}}},
		{TEXT("sharpen"), {TEXT("a, amount=1, radius=0.003"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			const FValue Soft = This.Blur(Args[0], Args[2].At(0, 0));
			Out = This.Map(Args[0].Channels, {&Args[0]}, [&](const int32 Pixel, const int32 Channel) { return Args[0].At(Pixel, Channel) + (Args[0].At(Pixel, Channel) - Soft.At(Pixel, Channel)) * Args[1].At(Pixel, 0); });
			return true;
		}}},
		{TEXT("move"), {TEXT("a, x, y"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Map(Args[0].Channels, {&Args[0]}, [&](const int32 Pixel, const int32 Channel)
			{
				return This.Sample(Args[0], (Pixel % This.SizeX + 0.5f) / This.SizeX - Args[1].At(Pixel, 0), (Pixel / This.SizeX + 0.5f) / This.SizeY - Args[2].At(Pixel, 0), Channel);
			});
			return true;
		}}},
		{TEXT("warp"), {TEXT("a, by, amount=0.05"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			// The second direction takes the same pattern from another place
			Out = This.Map(Args[0].Channels, {&Args[0]}, [&](const int32 Pixel, const int32 Channel)
			{
				const float U = (Pixel % This.SizeX + 0.5f) / This.SizeX;
				const float V = (Pixel / This.SizeX + 0.5f) / This.SizeY;
				const float Amount = Args[2].At(Pixel, 0);
				return This.Sample(Args[0], U + (Args[1].At(Pixel, 0) - 0.5f) * Amount, V + (This.Sample(Args[1], U + 0.37f, V + 0.71f, 0) - 0.5f) * Amount, Channel);
			});
			return true;
		}}},
		{TEXT("repeat"), {TEXT("a, x, y=0"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			const float X = Args[1].At(0, 0);
			const float Y = Args[2].At(0, 0) > 0.0f ? Args[2].At(0, 0) : X;
			Out = This.Map(Args[0].Channels, {&Args[0]}, [&](const int32 Pixel, const int32 Channel)
			{
				// Enough samples for every pixel it covers
				const int32 Nx = FMath::Clamp(FMath::CeilToInt(X), 1, 8);
				const int32 Ny = FMath::Clamp(FMath::CeilToInt(Y), 1, 8);
				float Sum = 0.0f;
				for (int32 Index = 0; Index < Nx * Ny; ++Index)
				{
					Sum += This.Sample(Args[0], (Pixel % This.SizeX + (Index % Nx + 0.5f) / Nx) / This.SizeX * X, (Pixel / This.SizeX + (Index / Nx + 0.5f) / Ny) / This.SizeY * Y, Channel);
				}
				return Sum / (Nx * Ny);
			});
			return true;
		}}},
		{TEXT("rotate"), {TEXT("a, degrees"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			Out = This.Map(Args[0].Channels, {&Args[0]}, [&](const int32 Pixel, const int32 Channel)
			{
				const FVector2f At = FVector2f((Pixel % This.SizeX + 0.5f) / This.SizeX - 0.5f, (Pixel / This.SizeX + 0.5f) / This.SizeY - 0.5f).GetRotated(-Args[1].At(Pixel, 0));
				return This.Sample(Args[0], At.X + 0.5f, At.Y + 0.5f, Channel);
			});
			return true;
		}}},
		{TEXT("seamless"), {TEXT("a, blend=0.25"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			// Near two borders the picture turns into its own middle part, one direction after the other or the seams cross
			const float Blend = FMath::Clamp(Args[1].At(0, 0), 0.01f, 0.5f);
			const auto Close = [&This, Blend](const FValue& From, const bool bAcross)
			{
				return This.Map(From.Channels, {&From}, [&](const int32 Pixel, const int32 Channel)
				{
					const float U = (Pixel % This.SizeX + 0.5f) / This.SizeX;
					const float V = (Pixel / This.SizeX + 0.5f) / This.SizeY;
					const float Along = bAcross ? U : V;
					const float Inside = FMath::SmoothStep(0.0f, Blend, FMath::Min(Along, 1.0f - Along));
					return FMath::Lerp(This.Sample(From, bAcross ? U + 0.5f : U, bAcross ? V : V + 0.5f, Channel), From.At(Pixel, Channel), Inside);
				});
			};
			const FValue Across = Close(Args[0], true);
			Out = Close(Across, false);
			return true;
		}}},

		// Maps of a height
		{TEXT("normal"), {TEXT("height, strength=1"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			const FValue& Relief = Args[0];
			Out = This.Map(3, {}, [&](const int32 Pixel, const int32 Channel)
			{
				const int32 X = Pixel % This.SizeX;
				const int32 Y = Pixel / This.SizeX;
				const auto Pick = [&](const int32 Dx, const int32 Dy) { return Relief.At((Y + Dy + This.SizeY) % This.SizeY * This.SizeX + (X + Dx + This.SizeX) % This.SizeX, 0); };
				const float Strength = Args[1].At(Pixel, 0) * 0.03f;
				const FVector3f Normal = FVector3f((Pick(-1, 0) - Pick(1, 0)) * 0.5f * This.SizeX * Strength, (Pick(0, -1) - Pick(0, 1)) * 0.5f * This.SizeY * Strength, 1.0f).GetSafeNormal();
				return Normal[Channel] * 0.5f + 0.5f;
			});
			return true;
		}}},
		{TEXT("ao"), {TEXT("height, radius=0.03, strength=1"), [](FThis& This, FArgs& Args, FValue& Out)
		{
			const FValue& Relief = Args[0];
			Out = This.Map(1, {&Args[0]}, [&](const int32 Pixel, int32)
			{
				const float U = (Pixel % This.SizeX + 0.5f) / This.SizeX;
				const float V = (Pixel / This.SizeX + 0.5f) / This.SizeY;
				float Hidden = 0.0f;
				for (int32 Turn = 0; Turn < 12; ++Turn)
				{
					float Highest = 0.0f;
					for (int32 Step = 1; Step <= 4; ++Step)
					{
						const float Far = Args[1].At(Pixel, 0) * Step / 4.0f;
						const float Rise = This.Sample(Relief, U + FMath::Cos(Turn * UE_PI / 6.0f) * Far, V + FMath::Sin(Turn * UE_PI / 6.0f) * Far, 0) - Relief.At(Pixel, 0);
						Highest = FMath::Max(Highest, Rise * 0.1f / Far);
					}
					Hidden += Highest / FMath::Sqrt(1.0f + Highest * Highest);
				}
				return FMath::Clamp(1.0f - Hidden / 12.0f * Args[2].At(Pixel, 0), 0.0f, 1.0f);
			});
			return true;
		}}},
	};
	return Table;
}

FString FClaireonTextureScript::Help()
{
	FString Out;
	for (const TPair<FString, FFunction>& Function : Functions())
	{
		Out += (Out.IsEmpty() ? TEXT("") : TEXT(", ")) + Function.Key + TEXT("(") + Function.Value.Parameters + TEXT(")");
	}
	return Out + TEXT(", ramp(a, #202020, 0.4, #806040, #ffffff), load(\"file or asset\"), imagine(\"what to draw\", seed=1, tile=1)");
}

bool FClaireonTextureScript::Fail(const FString& Reason)
{
	Error = Error.IsEmpty() ? Reason : Error;
	return false;
}

void FClaireonTextureScript::SkipSpace()
{
	while (At < Text.Len() && FChar::IsWhitespace(Text[At]))
	{
		++At;
	}
}

bool FClaireonTextureScript::Take(const TCHAR Sign)
{
	SkipSpace();
	if (At < Text.Len() && Text[At] == Sign)
	{
		++At;
		return true;
	}
	return false;
}

FString FClaireonTextureScript::TakeName()
{
	SkipSpace();
	const int32 From = At;
	while (At < Text.Len() && (FChar::IsAlnum(Text[At]) || Text[At] == TEXT('_')))
	{
		++At;
	}
	return Text.Mid(From, At - From);
}

bool FClaireonTextureScript::Binary(const TCHAR Sign, const FValue& A, const FValue& B, FValue& Out) const
{
	Out = Map(FMath::Max(A.Channels, B.Channels), {&A, &B}, [&](const int32 Pixel, const int32 Channel)
	{
		const float X = A.At(Pixel, Channel);
		const float Y = B.At(Pixel, Channel);
		switch (Sign)
		{
			case TEXT('+'): return X + Y;
			case TEXT('-'): return X - Y;
			case TEXT('*'): return X * Y;
			case TEXT('^'): return FMath::Pow(FMath::Max(X, 0.0f), Y);
			default: return FMath::Abs(Y) < 0.000001f ? 0.0f : X / Y;
		}
	});
	return true;
}

bool FClaireonTextureScript::ParseSum(FValue& Out)
{
	if (!ParseProduct(Out))
	{
		return false;
	}
	for (;;)
	{
		const TCHAR Sign = Take(TEXT('+')) ? TEXT('+') : Take(TEXT('-')) ? TEXT('-') : 0;
		FValue Right;
		if (!Sign)
		{
			return true;
		}
		const FValue Left = MoveTemp(Out);
		if (!ParseProduct(Right) || !Binary(Sign, Left, Right, Out))
		{
			return false;
		}
	}
}

bool FClaireonTextureScript::ParseProduct(FValue& Out)
{
	if (!ParseUnary(Out))
	{
		return false;
	}
	for (;;)
	{
		const TCHAR Sign = Take(TEXT('*')) ? TEXT('*') : Take(TEXT('/')) ? TEXT('/') : 0;
		FValue Right;
		if (!Sign)
		{
			return true;
		}
		const FValue Left = MoveTemp(Out);
		if (!ParseUnary(Right) || !Binary(Sign, Left, Right, Out))
		{
			return false;
		}
	}
}

bool FClaireonTextureScript::ParseUnary(FValue& Out)
{
	if (!Take(TEXT('-')))
	{
		return ParsePower(Out);
	}
	FValue Value;
	return ParseUnary(Value) && Binary(TEXT('-'), Constant(0.0f), Value, Out);
}

bool FClaireonTextureScript::ParsePower(FValue& Out)
{
	if (!ParseAtom(Out))
	{
		return false;
	}
	if (!Take(TEXT('^')))
	{
		return true;
	}
	const FValue Left = MoveTemp(Out);
	FValue Right;
	return ParseUnary(Right) && Binary(TEXT('^'), Left, Right, Out);
}

bool FClaireonTextureScript::Swizzle(FValue& Value, const FString& Letters)
{
	TArray<int32> Picked;
	for (const TCHAR Letter : Letters)
	{
		int32 Index = INDEX_NONE;
		FString(TEXT("rgba")).FindChar(Letter, Index);
		Picked.Add(Index);
	}
	if (Picked.IsEmpty() || Picked.Num() > 4 || Picked.Num() == 2 || Picked.Contains(INDEX_NONE))
	{
		return Fail(FString::Printf(TEXT("'.%s' is not one, three or four of the channels r, g, b and a"), *Letters));
	}
	const FValue From = MoveTemp(Value);
	Value = Map(Picked.Num(), {&From}, [&](const int32 Pixel, const int32 Channel) { return From.At(Pixel, Picked[Channel]); });
	return true;
}

bool FClaireonTextureScript::ParseAtom(FValue& Out)
{
	SkipSpace();
	if (At >= Text.Len())
	{
		return Fail(TEXT("the line ends too early"));
	}
	const TCHAR Sign = Text[At];
	bool bOk = true;
	if (Take(TEXT('(')))
	{
		bOk = ParseSum(Out) && (Take(TEXT(')')) || Fail(TEXT("a ')' is missing")));
	}
	else if (Sign == TEXT('#'))
	{
		++At;
		const FString Hex = TakeName();
		if ((Hex.Len() != 6 && Hex.Len() != 8) || Hex.FindLastCharByPredicate([](const TCHAR Letter) { return !FChar::IsHexDigit(Letter); }) != INDEX_NONE)
		{
			return Fail(FString::Printf(TEXT("'#%s' is not a color like #8a7a5a"), *Hex));
		}
		const FColor Color = FColor::FromHex(Hex);
		Out.Channels = Hex.Len() / 2;
		Out.Data = {Color.R / 255.0f, Color.G / 255.0f, Color.B / 255.0f};
		if (Out.Channels == 4)
		{
			Out.Data.Add(Color.A / 255.0f);
		}
	}
	else if (FChar::IsDigit(Sign) || Sign == TEXT('.'))
	{
		const int32 From = At;
		while (At < Text.Len() && (FChar::IsDigit(Text[At]) || Text[At] == TEXT('.')))
		{
			++At;
		}
		Out = Constant(FCString::Atof(*Text.Mid(From, At - From)));
	}
	else
	{
		const FString Name = TakeName();
		if (Name.IsEmpty())
		{
			return Fail(FString::Printf(TEXT("'%c' is not expected here"), Sign));
		}
		if (Take(TEXT('(')))
		{
			bOk = ParseCall(Name, Out);
		}
		else if (const FValue* Known = Names.Find(Name))
		{
			Out = *Known;
		}
		else if (Name == TEXT("x") || Name == TEXT("y") || Name == TEXT("radius") || Name == TEXT("angle"))
		{
			Out = Map(1, {}, [&](const int32 Pixel, int32)
			{
				const float U = (Pixel % SizeX + 0.5f) / SizeX;
				const float V = (Pixel / SizeX + 0.5f) / SizeY;
				return Name == TEXT("x") ? U : Name == TEXT("y") ? V : Name == TEXT("radius") ? FVector2f(U - 0.5f, V - 0.5f).Size() * 2.0f : FMath::Atan2(V - 0.5f, U - 0.5f) / (UE_PI * 2.0f) + 0.5f;
			});
		}
		else
		{
			return Fail(FString::Printf(TEXT("there is no '%s' above this line%s"), *Name, Functions().Contains(Name) ? *FString::Printf(TEXT(", the function is %s(%s)"), *Name, Functions()[Name].Parameters) : TEXT("")));
		}
	}
	while (bOk && At < Text.Len() && Text[At] == TEXT('.'))
	{
		++At;
		bOk = Swizzle(Out, TakeName());
	}
	return bOk;
}

bool FClaireonTextureScript::ParseCall(const FString& Name, FValue& Out)
{
	if (Name == TEXT("load"))
	{
		SkipSpace();
		const int32 End = Text.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
		if (At >= Text.Len() || Text[At] != TEXT('"') || End == INDEX_NONE)
		{
			return Fail(TEXT("load needs a path in quotes, like load(\"C:/Photo.png\") or load(\"/Game/Textures/T_Wall\")"));
		}
		const FString Path = Text.Mid(At + 1, End - At - 1);
		At = End + 1;
		return Load(Path, Out) && (Take(TEXT(')')) || Fail(TEXT("a ')' is missing after the path")));
	}

	FString Words;
	if (Name == TEXT("imagine"))
	{
		SkipSpace();
		const int32 End = Text.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
		if (At >= Text.Len() || Text[At] != TEXT('"') || End == INDEX_NONE)
		{
			return Fail(TEXT("imagine needs a description in quotes, like imagine(\"mossy stone wall, top down, even light\", seed=1)"));
		}
		Words = Text.Mid(At + 1, End - At - 1);
		At = End + 1;
		Take(TEXT(','));
	}

	TArray<FValue> Args;
	TMap<FString, FValue> Named;
	while (!Take(TEXT(')')))
	{
		if ((Args.Num() || Named.Num()) && !Take(TEXT(',')))
		{
			return Fail(FString::Printf(TEXT("a ',' or ')' is missing in %s(...)"), *Name));
		}
		const int32 Start = At;
		const FString Key = TakeName();
		const bool bNamed = !Key.IsEmpty() && Take(TEXT('='));
		At = bNamed ? At : Start;
		FValue Value;
		if (!ParseSum(Value))
		{
			return false;
		}
		if (bNamed)
		{
			Named.Add(Key, MoveTemp(Value));
		}
		else if (Named.Num())
		{
			return Fail(FString::Printf(TEXT("%s(...) has a value without a name after a named one"), *Name));
		}
		else
		{
			Args.Add(MoveTemp(Value));
		}
	}

	if (Name == TEXT("imagine"))
	{
		FClaireonImageModel::FRequest Request;
		Request.Prompt = Words;
		const FValue* Seed = Args.IsValidIndex(0) ? &Args[0] : Named.Find(TEXT("seed"));
		const FValue* Tile = Args.IsValidIndex(1) ? &Args[1] : Named.Find(TEXT("tile"));
		if (Words.TrimStartAndEnd().IsEmpty() || (Seed ? 1 : 0) + (Tile ? 1 : 0) != Args.Num() + Named.Num())
		{
			return Fail(TEXT("it is imagine(\"what to draw\", seed=1, tile=1)"));
		}
		Request.Seed = Seed ? FMath::RoundToInt(Seed->At(0, 0)) : 1;
		Request.bTile = !Tile || Tile->At(0, 0) > 0.0f;
		// The model draws best at about 1024 pixels
		const float Scale = 1024.0f / FMath::Max(SizeX, SizeY);
		Request.Width = FMath::Max(256, FMath::RoundToInt(SizeX * Scale / 64.0f) * 64);
		Request.Height = FMath::Max(256, FMath::RoundToInt(SizeY * Scale / 64.0f) * 64);
		FString File;
		return FClaireonImageModel::Get().Draw(Request, 40.0, File, Error) && Load(File, Out);
	}
	if (Name == TEXT("ramp"))
	{
		// A number before a color is its place, the others share the space between
		TArray<TPair<float, FLinearColor>> Stops;
		float Place = -1.0f;
		for (int32 Index = 1; Index < Args.Num(); ++Index)
		{
			if (Args[Index].Channels == 1 && Index + 1 < Args.Num() && Args[Index + 1].Channels > 1)
			{
				Place = Args[Index].At(0, 0);
				continue;
			}
			Stops.Emplace(Place, FLinearColor(Args[Index].At(0, 0), Args[Index].At(0, 1), Args[Index].At(0, 2), Args[Index].At(0, 3)));
			Place = -1.0f;
		}
		if (Stops.Num() < 2 || Named.Num())
		{
			return Fail(TEXT("ramp needs a value and at least two colors, like ramp(height, #202020, 0.4, #806040, #ffffff)"));
		}
		Stops[0].Key = FMath::Max(Stops[0].Key, 0.0f);
		Stops.Last().Key = Stops.Last().Key < 0.0f ? 1.0f : Stops.Last().Key;
		for (int32 Index = 1; Index < Stops.Num(); ++Index)
		{
			int32 Next = Index;
			while (Stops[Next].Key < 0.0f)
			{
				++Next;
			}
			Stops[Index].Key = FMath::Lerp(Stops[Index - 1].Key, Stops[Next].Key, 1.0f / (Next - Index + 1));
		}
		const FValue& By = Args[0];
		Out = Map(3, {&By}, [&](const int32 Pixel, const int32 Channel)
		{
			const float Value = By.At(Pixel, 0);
			int32 Index = 1;
			while (Index + 1 < Stops.Num() && Value > Stops[Index].Key)
			{
				++Index;
			}
			const float Part = FMath::Clamp((Value - Stops[Index - 1].Key) / FMath::Max(Stops[Index].Key - Stops[Index - 1].Key, 0.00001f), 0.0f, 1.0f);
			return FMath::Lerp(Stops[Index - 1].Value.Component(Channel), Stops[Index].Value.Component(Channel), Part);
		});
		return true;
	}

	const FFunction* Function = Functions().Find(Name);
	if (!Function)
	{
		return Fail(FString::Printf(TEXT("there is no function '%s'. Functions: %s"), *Name, *Help()));
	}
	TArray<FString> Parameters;
	FString(Function->Parameters).ParseIntoArray(Parameters, TEXT(","));
	const FString Usage = FString::Printf(TEXT("%s(%s)"), *Name, Function->Parameters);
	if (Args.Num() > Parameters.Num())
	{
		return Fail(FString::Printf(TEXT("too many values, it is %s"), *Usage));
	}
	for (int32 Index = 0; Index < Parameters.Num(); ++Index)
	{
		FString Key = Parameters[Index].TrimStartAndEnd();
		FString Default;
		const bool bOptional = Key.Split(TEXT("="), &Key, &Default);
		FValue Value;
		const bool bGiven = Named.RemoveAndCopyValue(Key, Value);
		if (Index < Args.Num())
		{
			if (bGiven)
			{
				return Fail(FString::Printf(TEXT("'%s' is given twice, it is %s"), *Key, *Usage));
			}
			continue;
		}
		if (!bGiven && !bOptional)
		{
			return Fail(FString::Printf(TEXT("'%s' is missing, it is %s"), *Key, *Usage));
		}
		Args.Add(bGiven ? MoveTemp(Value) : Constant(FCString::Atof(*Default)));
	}
	if (Named.Num())
	{
		return Fail(FString::Printf(TEXT("there is no '%s', it is %s"), *Named.CreateConstIterator()->Key, *Usage));
	}
	return Function->Body(*this, Args, Out);
}

bool FClaireonTextureScript::RunFrame(const TArray<FString>& Lines, const int32 Frame, FString& OutError)
{
	Names.Reset();
	Names.Add(TEXT("t"), Constant(static_cast<float>(Frame) / (FramesX * FramesY)));
	int32 Output = 0;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		FString Name;
		FString Kind;
		if (Lines[Index].IsEmpty() || !Lines[Index].Split(TEXT("="), &Name, &Text))
		{
			continue;
		}
		Name = Name.TrimStartAndEnd().TrimQuotes();
		FString Before;
		if (Text.Split(TEXT(" as "), &Before, &Kind, ESearchCase::CaseSensitive, ESearchDir::FromEnd) && !Kind.Contains(TEXT("\"")))
		{
			Text = Before;
		}
		At = 0;
		Error.Reset();
		FValue Value;
		if (ParseSum(Value))
		{
			SkipSpace();
			if (At < Text.Len())
			{
				Fail(FString::Printf(TEXT("'%s' is not expected here"), *Text.Mid(At)));
			}
		}
		if (!Error.IsEmpty())
		{
			OutError = FString::Printf(TEXT("script line %d: %s"), Index + 1, *Error);
			return false;
		}
		if (!Name.Contains(TEXT("/")))
		{
			Names.Add(Name, MoveTemp(Value));
			continue;
		}
		if (Frame == 0)
		{
			FOutput& New = Outputs.AddDefaulted_GetRef();
			New.Path = Name;
			New.Kind = Kind.TrimStartAndEnd();
			New.Value.Channels = Value.Channels;
			New.Value.Data.SetNumZeroed(static_cast<int64>(Width) * Height * Value.Channels);
		}
		FValue& Sheet = Outputs[Output++].Value;
		if (Sheet.Channels != Value.Channels)
		{
			OutError = FString::Printf(TEXT("script line %d: the frames have different numbers of channels"), Index + 1);
			return false;
		}
		const int32 Left = Frame % FramesX * SizeX;
		const int32 Top = Frame / FramesX * SizeY;
		for (int32 Pixel = 0; Pixel < SizeX * SizeY; ++Pixel)
		{
			for (int32 Channel = 0; Channel < Value.Channels; ++Channel)
			{
				Sheet.Data[((Top + Pixel / SizeX) * Width + Left + Pixel % SizeX) * Value.Channels + Channel] = Value.At(Pixel, Channel);
			}
		}
	}
	return true;
}

bool FClaireonTextureScript::Run(const FString& Script, FString& OutError)
{
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		FString& Line = Lines[Index];
		// A color has no space after its sign
		for (int32 Place = 0; Place < Line.Len(); ++Place)
		{
			if (Line[Place] == TEXT('#') && (Place + 1 == Line.Len() || FChar::IsWhitespace(Line[Place + 1])))
			{
				Line.LeftInline(Place);
			}
		}
		Line.TrimStartAndEndInline();
		const bool bSize = Line.StartsWith(TEXT("size "));
		if (bSize || Line.StartsWith(TEXT("frames ")))
		{
			TArray<FString> Numbers;
			Line.Mid(bSize ? 5 : 7).ParseIntoArray(Numbers, TEXT("x"));
			const int32 A = Numbers.Num() ? FCString::Atoi(*Numbers[0]) : 0;
			const int32 B = Numbers.Num() == 2 ? FCString::Atoi(*Numbers[1]) : A;
			if (Numbers.Num() > 2 || FMath::Min(A, B) < (bSize ? 4 : 1) || FMath::Max(A, B) > (bSize ? 4096 : 32))
			{
				OutError = FString::Printf(TEXT("script line %d: '%s' is not like 'size 1024', 'size 2048x1024' (4 to 4096) or 'frames 8x8' (1 to 32)"), Index + 1, *Line);
				return false;
			}
			(bSize ? Width : FramesX) = A;
			(bSize ? Height : FramesY) = B;
			Line.Reset();
		}
		else if (!Line.IsEmpty() && !Line.Contains(TEXT("=")))
		{
			OutError = FString::Printf(TEXT("script line %d: '%s' is not 'name = value', '/Game/Folder/T_Name = value', 'size 1024' or 'frames 8x8'"), Index + 1, *Line);
			return false;
		}
	}
	if (Width % FramesX || Height % FramesY)
	{
		OutError = FString::Printf(TEXT("%dx%d frames do not fit into %dx%d pixels"), FramesX, FramesY, Width, Height);
		return false;
	}
	SizeX = Width / FramesX;
	SizeY = Height / FramesY;
	for (int32 Frame = 0; Frame < FramesX * FramesY; ++Frame)
	{
		if (!RunFrame(Lines, Frame, OutError))
		{
			return false;
		}
	}
	if (Outputs.IsEmpty())
	{
		OutError = TEXT("nothing is made, a line needs a path before '=', like '/Game/Textures/T_Wall = color' or '\"C:/Wall.png\" = color'");
		return false;
	}
	return true;
}
