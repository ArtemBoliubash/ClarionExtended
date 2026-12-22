// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMaterialInstanceScript.h"
#include "Tools/ClaireonMaterialScript.h"
#include "Tools/ClaireonPropertyText.h"
#include "Curves/CurveLinearColor.h"
#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialLayersFunctions.h"
#include "Materials/MaterialParameterCollection.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "StaticParameterSet.h"
#include "VT/RuntimeVirtualTexture.h"

FClaireonMaterialInstanceScript::FClaireonMaterialInstanceScript(UMaterialInstanceConstant* InInstance, const UMaterialInstanceConstant* InOriginal)
	: Instance(InInstance)
	, Original(InOriginal ? InOriginal : InInstance)
{
	FindParameters();
}

void FClaireonMaterialInstanceScript::FindParameters()
{
	Parameters.Reset();
	for (int32 Type = 0; Type < NumMaterialParameterTypes && Instance->Parent; ++Type)
	{
		TMap<FMaterialParameterInfo, FMaterialParameterMetadata> Found;
		Instance->GetAllParametersOfType(static_cast<EMaterialParameterType>(Type), Found);
		for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& Each : Found)
		{
			Parameters.Add({ Each.Key, Each.Value });
		}
	}
}

TArray<FStaticSwitchParameter>& FClaireonMaterialInstanceScript::Switches() const
{
	const FStructProperty* Property = FindFProperty<FStructProperty>(UMaterialInstance::StaticClass(), TEXT("StaticParametersRuntime"));
	return Property->ContainerPtrToValuePtr<FStaticParameterSetRuntimeData>(Instance)->StaticSwitchParameters;
}

FString FClaireonMaterialInstanceScript::ValueText(const FMaterialParameterMetadata& Meta)
{
	const FMaterialParameterValue& Value = Meta.Value;
	switch (Value.Type)
	{
	case EMaterialParameterType::Scalar:
		return FString::SanitizeFloat(Value.AsScalar()) + (Meta.bUsedAsAtlasPosition ? FString::Printf(TEXT("  # curve %s"), *Meta.ScalarCurve.ToString()) : FString());
	case EMaterialParameterType::Vector:
		return FClaireonPropertyText::ShortNumbers(Value.AsLinearColor().ToString().Replace(TEXT(" "), TEXT(",")));
	case EMaterialParameterType::DoubleVector:
		return FClaireonPropertyText::ShortNumbers(Value.AsVector4d().ToString());
	case EMaterialParameterType::StaticSwitch:
		return Value.AsStaticSwitch() ? TEXT("True") : TEXT("False");
	case EMaterialParameterType::StaticComponentMask:
	{
		const FString Channels = FString(Value.Bool[0] ? TEXT("R") : TEXT("")) + (Value.Bool[1] ? TEXT("G") : TEXT("")) + (Value.Bool[2] ? TEXT("B") : TEXT("")) + (Value.Bool[3] ? TEXT("A") : TEXT(""));
		return Channels.IsEmpty() ? TEXT("None") : Channels;
	}
	case EMaterialParameterType::Font:
		return FString::Printf(TEXT("%s, %d"), *GetPathNameSafe(Value.Font.Value), Value.Font.Page);
	case EMaterialParameterType::ParameterCollection:
		return GetPathNameSafe(Value.ParameterCollection);
	case EMaterialParameterType::TextureCollection:
		return GetPathNameSafe(Value.TextureCollection);
	default:
		return GetPathNameSafe(Value.AsTextureObject());
	}
}

bool FClaireonMaterialInstanceScript::ParseValue(const FString& Text, FMaterialParameterValue& Value)
{
	const auto LoadAsset = [](const FString& Path, auto*& OutAsset)
	{
		using FAsset = std::remove_reference_t<decltype(*OutAsset)>;
		OutAsset = Path == TEXT("None") ? nullptr : LoadObject<FAsset>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
		return OutAsset || Path == TEXT("None");
	};
	switch (Value.Type)
	{
	case EMaterialParameterType::Scalar:
		return LexTryParseString(Value.Float[0], *Text);
	case EMaterialParameterType::Vector:
	{
		// Alpha can be left out
		FLinearColor Color = FLinearColor::White;
		const bool bOk = Color.InitFromString(Text);
		Value = FMaterialParameterValue(Color);
		return bOk;
	}
	case EMaterialParameterType::StaticSwitch:
		Value.Bool[0] = Text == TEXT("True");
		return Value.Bool[0] || Text == TEXT("False");
	case EMaterialParameterType::StaticComponentMask:
	{
		const FString Channels = Text == TEXT("None") ? FString() : Text;
		const FString Names = TEXT("RGBA");
		int32 Known = 0;
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Value.Bool[Index] = Channels.Contains(Names.Mid(Index, 1));
			Known += Value.Bool[Index] ? 1 : 0;
		}
		return Known == Channels.Len();
	}
	case EMaterialParameterType::Texture:
		return LoadAsset(Text, Value.Texture);
	case EMaterialParameterType::TextureCollection:
		return LoadAsset(Text, Value.TextureCollection);
	case EMaterialParameterType::RuntimeVirtualTexture:
		return LoadAsset(Text, Value.RuntimeVirtualTexture);
	case EMaterialParameterType::SparseVolumeTexture:
		return LoadAsset(Text, Value.SparseVolumeTexture);
	case EMaterialParameterType::Font:
	{
		FString Path = Text;
		FString Page;
		Text.Split(TEXT(","), &Path, &Page);
		Value.Font.Page = FCString::Atoi(*Page);
		return LoadAsset(Path.TrimEnd(), Value.Font.Value);
	}
	default:
		return false;
	}
}

void FClaireonMaterialInstanceScript::WriteParameters(EMaterialParameterAssociation Association, int32 Index, const FString& Indent, bool bAll, FString& Out) const
{
	for (const FParameter& Each : Parameters)
	{
		const bool bFixed = Each.Meta.Value.Type == EMaterialParameterType::ParameterCollection || Each.Meta.Value.Type == EMaterialParameterType::DoubleVector;
		if (Each.Info.Association == Association && Each.Info.Index == Index && (Each.Meta.bOverride || (bAll && !bFixed)))
		{
			Out += Indent + (Each.Meta.bOverride && !bFixed ? TEXT("") : TEXT("# ")) + (Association == BlendParameter ? TEXT("Blend.") : TEXT("")) + Each.Info.Name.ToString() + TEXT(" = ") + ValueText(Each.Meta) + TEXT("\n");
		}
	}
}

FString FClaireonMaterialInstanceScript::Write(bool bAll) const
{
	FString Out = FString::Printf(TEXT("Parent = %s\n"), *GetPathNameSafe(Instance->Parent));
	Out += FClaireonPropertyText::Write(Instance, FString(), { TEXT("Parent"), TEXT("BasePropertyOverrides"), TEXT("AssetImportData"), TEXT("AssetUserData"), TEXT("ScalarParameterValues"), TEXT("VectorParameterValues"), TEXT("DoubleVectorParameterValues"), TEXT("TextureParameterValues"),
		TEXT("TextureCollectionParameterValues"), TEXT("ParameterCollectionParameterValues"), TEXT("RuntimeVirtualTextureParameterValues"), TEXT("SparseVolumeTextureParameterValues"), TEXT("FontParameterValues") });
	for (TFieldIterator<FProperty> It(FMaterialInstanceBasePropertyOverrides::StaticStruct()); It; ++It)
	{
		const FBoolProperty* Flag = FindFProperty<FBoolProperty>(FMaterialInstanceBasePropertyOverrides::StaticStruct(), FName(*It->GetMetaData(TEXT("EditCondition"))));
		if (Flag && Flag->GetPropertyValue_InContainer(&Instance->BasePropertyOverrides))
		{
			FClaireonPropertyText::WriteValue(*It, TEXT("BasePropertyOverrides.") + It->GetName(), It->ContainerPtrToValuePtr<void>(&Instance->BasePropertyOverrides), Instance, FString(), Out);
		}
	}
	WriteParameters(GlobalParameter, INDEX_NONE, FString(), bAll, Out);

	FMaterialLayersFunctions Layers;
	const bool bLayers = Instance->GetMaterialLayers(Layers);
	const bool bOwn = Instance->GetStaticParameters().bHasMaterialLayers;
	for (int32 Index = 0; bLayers && Index < Layers.Layers.Num(); ++Index)
	{
		const FString Line = WriteLayer(Layers, Index);
		const bool bInherited = !bOwn || Layers.EditorOnly.LayerLinkStates[Index] == EMaterialLayerLinkState::LinkedToParent;
		Out += bInherited ? FString::Printf(TEXT("Layer[%d]  # from the parent: %s\n"), Index, *Line.Mid(Line.Find(TEXT("=")) + 2)) : Line + TEXT("\n");
		WriteParameters(LayerParameter, Index, TEXT("  "), bAll, Out);
		WriteParameters(BlendParameter, Index - 1, TEXT("  "), bAll && Index > 0, Out);
	}
	return Out;
}

bool FClaireonMaterialInstanceScript::IsLayerLine(const FString& Line)
{
	return Line.StartsWith(TEXT("Layer[")) || Line.StartsWith(TEXT("del Layer["));
}

FString FClaireonMaterialInstanceScript::WriteLayer(const FMaterialLayersFunctions& Layers, int32 Index)
{
	FString Out = FString::Printf(TEXT("Layer[%d] = %s"), Index, *GetPathNameSafe(Layers.Layers[Index]));
	if (Index > 0 && Layers.Blends[Index - 1])
	{
		Out += TEXT(", ") + Layers.Blends[Index - 1]->GetPathName();
	}
	const FString Name = Layers.EditorOnly.LayerNames[Index].ToString();
	if (Name != (Index > 0 ? FString::Printf(TEXT("Layer %d"), Index) : TEXT("Background")))
	{
		Out += FString::Printf(TEXT(", \"%s\""), *Name);
	}
	return Out + (Layers.EditorOnly.LayerStates[Index] ? TEXT("") : TEXT(", hidden"));
}

bool FClaireonMaterialInstanceScript::RunLayer(FMaterialLayersFunctions& Layers, const FString& Line, int32& OutRemoved, FString& OutError)
{
	OutRemoved = INDEX_NONE;
	const int32 Open = Line.Find(TEXT("["));
	const int32 Close = Line.Find(TEXT("]"));
	const FString Number = Line.Mid(Open + 1, Close - Open - 1);
	const int32 Index = FCString::Atoi(*Number);
	const bool bRemove = Line.StartsWith(TEXT("del "));
	const int32 Count = Layers.Layers.Num();
	if (Close == INDEX_NONE || !Number.IsNumeric() || Index < 0 || Index > Count || (Index == Count && bRemove))
	{
		OutError = FString::Printf(TEXT("there are %d layers, 'Layer[%d] = ...' adds one"), Count, Count);
		return false;
	}
	if (bRemove)
	{
		if (Index == 0)
		{
			OutError = TEXT("the layer at the bottom has to stay");
			return false;
		}
		OutRemoved = Index;
		Layers.RemoveBlendedLayerAt(Index);
		return true;
	}
	const FString Rest = Line.Mid(Close + 1).TrimStart();
	if (!Rest.StartsWith(TEXT("=")))
	{
		OutError = TEXT("a layer is set with 'Layer[1] = Layer, Blend, \"Name\", hidden'");
		return Rest.IsEmpty() && Index < Count;
	}

	UMaterialFunctionInterface* Layer = nullptr;
	UMaterialFunctionInterface* Blend = nullptr;
	FString Name = Index > 0 ? FString::Printf(TEXT("Layer %d"), Index) : TEXT("Background");
	bool bVisible = true;
	TArray<FString> Parts;
	int32 Start = 1;
	bool bQuoted = false;
	for (int32 At = 1; At <= Rest.Len(); ++At)
	{
		bQuoted = At < Rest.Len() && Rest[At] == TEXT('"') ? !bQuoted : bQuoted;
		if (At == Rest.Len() || (Rest[At] == TEXT(',') && !bQuoted))
		{
			Parts.Add(Rest.Mid(Start, At - Start).TrimStartAndEnd());
			Start = At + 1;
		}
	}
	for (int32 Part = 0; Part < Parts.Num(); ++Part)
	{
		if (Part > 0 && Parts[Part] == TEXT("hidden"))
		{
			bVisible = false;
			continue;
		}
		if (Part > 0 && Parts[Part].StartsWith(TEXT("\"")))
		{
			Name = Parts[Part].TrimQuotes();
			continue;
		}
		const EMaterialFunctionUsage Usage = Part == 0 ? EMaterialFunctionUsage::MaterialLayer : EMaterialFunctionUsage::MaterialLayerBlend;
		UMaterialFunctionInterface* Function = Parts[Part] == TEXT("None") ? nullptr : LoadObject<UMaterialFunctionInterface>(nullptr, *Parts[Part], nullptr, LOAD_NoWarn | LOAD_Quiet);
		if ((!Function && Parts[Part] != TEXT("None")) || (Function && Function->GetMaterialFunctionUsage() != Usage) || (Part > 0 && Index == 0))
		{
			OutError = Part > 0 && Index == 0 ? FString(TEXT("the layer at the bottom has no blend")) : FString::Printf(TEXT("'%s' is not a %s"), *Parts[Part], Part == 0 ? TEXT("material layer") : TEXT("material layer blend, a \"Name\" or 'hidden'"));
			return false;
		}
		(Part == 0 ? Layer : Blend) = Function;
	}
	if (Index == Count && Index == 0)
	{
		Layers.AddDefaultBackgroundLayer();
	}
	else if (Index == Count)
	{
		Layers.AppendBlendedLayer();
	}
	else
	{
		Layers.UnlinkLayerFromParent(Index);
	}
	Layers.Layers[Index] = Layer;
	if (Index > 0)
	{
		Layers.Blends[Index - 1] = Blend;
	}
	Layers.EditorOnly.LayerStates[Index] = bVisible;
	if (Layers.EditorOnly.LayerNames[Index].ToString() != Name)
	{
		Layers.EditorOnly.LayerNames[Index] = FText::FromString(Name);
	}
	return true;
}

TArray<FClaireonMaterialInstanceScript::FParameter> FClaireonMaterialInstanceScript::Find(const FString& Name, int32 Layer) const
{
	const auto Look = [this](const FString& Each, EMaterialParameterAssociation Association, int32 Index)
	{
		return Parameters.FilterByPredicate([&](const FParameter& Parameter) { return Parameter.Info.Association == Association && Parameter.Info.Index == Index && Parameter.Info.Name.ToString().TrimEnd() == Each; });
	};
	if (Layer == INDEX_NONE)
	{
		return Look(Name, GlobalParameter, INDEX_NONE);
	}
	const TArray<FParameter> Found = Look(Name, LayerParameter, Layer);
	return !Found.IsEmpty() || !Name.StartsWith(TEXT("Blend.")) ? Found : Look(Name.Mid(6), BlendParameter, Layer - 1);
}

bool FClaireonMaterialInstanceScript::SetParameter(const TArray<FParameter>& Found, const FString& Text, FString& OutError)
{
	FMaterialParameterValue Value;
	const FParameter* Taker = Found.FindByPredicate([&](const FParameter& Each)
	{
		Value = Each.Meta.Value;
		return ParseValue(Text, Value);
	});
	if (!Taker)
	{
		OutError = FString::Printf(TEXT("'%s' does not take '%s', it is '%s' now"), *Found[0].Info.Name.ToString(), *Text, *ValueText(Found[0].Meta));
		return false;
	}
	const FParameter& Parameter = *Taker;
	const FMaterialParameterInfo& Info = Parameter.Info;
	if (Parameter.Meta.bOverride && Value == Parameter.Meta.Value)
	{
		return true;
	}
	++ValuesSet;
	switch (Value.Type)
	{
	case EMaterialParameterType::Scalar: Instance->SetScalarParameterValueEditorOnly(Info, Value.AsScalar()); break;
	case EMaterialParameterType::Vector: Instance->SetVectorParameterValueEditorOnly(Info, Value.AsLinearColor()); break;
	case EMaterialParameterType::Texture: Instance->SetTextureParameterValueEditorOnly(Info, Value.Texture); break;
	case EMaterialParameterType::TextureCollection: Instance->SetTextureCollectionParameterValueEditorOnly(Info, Value.TextureCollection); break;
	case EMaterialParameterType::RuntimeVirtualTexture: Instance->SetRuntimeVirtualTextureParameterValueEditorOnly(Info, Value.RuntimeVirtualTexture); break;
	case EMaterialParameterType::SparseVolumeTexture: Instance->SetSparseVolumeTextureParameterValueEditorOnly(Info, Value.SparseVolumeTexture); break;
	case EMaterialParameterType::Font: Instance->SetFontParameterValueEditorOnly(Info, Value.Font.Value, Value.Font.Page); break;
	case EMaterialParameterType::StaticSwitch:
		Instance->SetStaticSwitchParameterValueEditorOnly(Info, Value.AsStaticSwitch());
		bShaders = true;
		break;
	default:
	{
		TArray<FStaticComponentMaskParameter>& Masks = Instance->GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters;
		Masks.RemoveAll([&Info](const FStaticComponentMaskParameter& Each) { return Each.ParameterInfo == Info; });
		Masks.Emplace(Info, Value.Bool[0], Value.Bool[1], Value.Bool[2], Value.Bool[3], true, Parameter.Meta.ExpressionGuid);
		bShaders = true;
	}
	}
	return true;
}

void FClaireonMaterialInstanceScript::ResetParameter(const FParameter& Parameter)
{
	const auto Remove = [&Parameter](auto& Values)
	{
		return Values.RemoveAll([&Parameter](const auto& Each) { return Each.ParameterInfo == Parameter.Info; });
	};
	int32 Count = 0;
	switch (Parameter.Meta.Value.Type)
	{
	case EMaterialParameterType::Scalar: Count = Remove(Instance->ScalarParameterValues); break;
	case EMaterialParameterType::Vector: Count = Remove(Instance->VectorParameterValues); break;
	case EMaterialParameterType::DoubleVector: Count = Remove(Instance->DoubleVectorParameterValues); break;
	case EMaterialParameterType::Texture: Count = Remove(Instance->TextureParameterValues); break;
	case EMaterialParameterType::TextureCollection: Count = Remove(Instance->TextureCollectionParameterValues); break;
	case EMaterialParameterType::ParameterCollection: Count = Remove(Instance->ParameterCollectionParameterValues); break;
	case EMaterialParameterType::RuntimeVirtualTexture: Count = Remove(Instance->RuntimeVirtualTextureParameterValues); break;
	case EMaterialParameterType::SparseVolumeTexture: Count = Remove(Instance->SparseVolumeTextureParameterValues); break;
	case EMaterialParameterType::Font: Count = Remove(Instance->FontParameterValues); break;
	case EMaterialParameterType::StaticSwitch: Count = Remove(Switches()); break;
	default: Count = Remove(Instance->GetEditorOnlyData()->StaticParameters.StaticComponentMaskParameters);
	}
	bShaders = bShaders || Parameter.Meta.Value.Type == EMaterialParameterType::StaticSwitch || Parameter.Meta.Value.Type == EMaterialParameterType::StaticComponentMask;
	Reset += Count;
}

bool FClaireonMaterialInstanceScript::SetParent(const FString& Path, FString& OutError)
{
	UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Parent)
	{
		OutError = FString::Printf(TEXT("material '%s' not found"), *Path);
		return false;
	}
	const UMaterialInterface* Above = Parent;
	while (Above && Above != Original && Above->IsA<UMaterialInstance>())
	{
		Above = CastChecked<UMaterialInstance>(Above)->Parent;
	}
	if (!Above || Above == Original)
	{
		OutError = FString::Printf(TEXT("'%s' cannot be the parent, it is a child of this instance or has no material"), *Path);
		return false;
	}
	if (Instance->Parent != Parent)
	{
		++ValuesSet;
		bShaders = true;
		Instance->SetParentEditorOnly(Parent, /*RecacheShader=*/false);
		Instance->UpdateCachedData();
		FindParameters();
	}
	return true;
}

bool FClaireonMaterialInstanceScript::SetOverride(const FString& Name, const FString& Value, FString& OutError)
{
	const UScriptStruct* Struct = FMaterialInstanceBasePropertyOverrides::StaticStruct();
	const FProperty* Property = FindFProperty<FProperty>(Struct, FName(*Name));
	const FBoolProperty* Flag = Property ? FindFProperty<FBoolProperty>(Struct, FName(*Property->GetMetaData(TEXT("EditCondition")))) : nullptr;
	if (!Flag)
	{
		TArray<FString> Known;
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			if (It->HasMetaData(TEXT("EditCondition")))
			{
				Known.Add(It->GetName());
			}
		}
		OutError = FString::Printf(TEXT("no override '%s'. There are: %s"), *Name, *FString::Join(Known, TEXT(", ")));
		return false;
	}
	FMaterialInstanceBasePropertyOverrides& Overrides = Instance->BasePropertyOverrides;
	const FMaterialInstanceBasePropertyOverrides Before = Overrides;
	if (!Value.IsEmpty() && !Property->ImportText_Direct(*Value, Property->ContainerPtrToValuePtr<void>(&Overrides), Instance, PPF_None))
	{
		OutError = FString::Printf(TEXT("'%s' does not take '%s'"), *Name, *Value);
		return false;
	}
	Flag->SetPropertyValue_InContainer(&Overrides, !Value.IsEmpty());
	if (Before != Overrides)
	{
		++(Value.IsEmpty() ? Reset : ValuesSet);
		bShaders = true;
	}
	return true;
}

bool FClaireonMaterialInstanceScript::Run(const FString& Script, FString& OutError)
{
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	int32 Layer = INDEX_NONE;
	for (int32 Number = 0; Number < Lines.Num(); ++Number)
	{
		const FString Line = FClaireonPropertyText::CleanLine(Lines[Number]);
		FString Text = Line.TrimStart();
		if (Text.IsEmpty())
		{
			continue;
		}
		const auto Fail = [&]
		{
			OutError = FString::Printf(TEXT("script line %d: %s"), Number + 1, *OutError);
			return false;
		};
		const bool bInside = Text.Len() < Line.Len();
		if (bInside && Layer == INDEX_NONE)
		{
			OutError = TEXT("only lines under 'Layer[0]' are indented");
			return Fail();
		}
		if (!bInside && IsLayerLine(Text))
		{
			FMaterialLayersFunctions Layers;
			if (!Instance->GetMaterialLayers(Layers))
			{
				OutError = TEXT("the material has no material layers");
				return Fail();
			}
			const FMaterialLayersFunctions Before = Layers;
			const FString NamesBefore = FString::JoinBy(Layers.EditorOnly.LayerNames, TEXT("\n"), [](const FText& Name) { return Name.ToString(); });
			int32 Removed = INDEX_NONE;
			Layer = Text.StartsWith(TEXT("del ")) ? INDEX_NONE : FCString::Atoi(*Text.Mid(6));
			if (!RunLayer(Layers, Text, Removed, OutError))
			{
				return Fail();
			}
			const bool bSame = Layers == Before && NamesBefore == FString::JoinBy(Layers.EditorOnly.LayerNames, TEXT("\n"), [](const FText& Name) { return Name.ToString(); });
			if (!bSame)
			{
				Instance->SetMaterialLayers(Layers);
				if (Removed != INDEX_NONE)
				{
					Instance->RemoveLayerParameterIndex(Removed);
				}
				Instance->UpdateCachedData();
				FindParameters();
				++LayersSet;
				bShaders = true;
			}
			continue;
		}
		Layer = bInside ? Layer : INDEX_NONE;

		const bool bReset = Text.RemoveFromStart(TEXT("del "));
		FString Name = Text;
		FString Value;
		const bool bSpaced = Text.Split(TEXT(" = "), &Name, &Value);
		if (!bReset && !bSpaced && !Text.Split(TEXT("="), &Name, &Value))
		{
			OutError = FString::Printf(TEXT("'%s' is not 'Parameter = value', 'del Parameter' or 'Layer[0]'"), *Text);
			return Fail();
		}
		Name.TrimStartAndEndInline();
		Value.TrimStartAndEndInline();
		// The list has the values from before the script
		FindParameters();
		const TArray<FParameter> Found = Find(Name, Layer);
		if (!Found.IsEmpty() && !bReset)
		{
			if (!SetParameter(Found, Value, OutError))
			{
				return Fail();
			}
			continue;
		}
		if (!Found.IsEmpty())
		{
			if (!Found.ContainsByPredicate([](const FParameter& Each) { return Each.Meta.bOverride; }))
			{
				OutError = FString::Printf(TEXT("the instance does not set '%s'"), *Name);
				return Fail();
			}
			for (const FParameter& Each : Found)
			{
				ResetParameter(Each);
			}
			continue;
		}
		FString Override = Name;
		if (Layer == INDEX_NONE && Override.RemoveFromStart(TEXT("BasePropertyOverrides.")))
		{
			if (Value.IsEmpty() && !bReset)
			{
				OutError = TEXT("the value is missing");
				return Fail();
			}
			if (!SetOverride(Override, bReset ? FString() : Value, OutError))
			{
				return Fail();
			}
			continue;
		}
		if (Layer == INDEX_NONE && !bReset && Name == TEXT("Parent"))
		{
			if (!SetParent(Value, OutError))
			{
				return Fail();
			}
			continue;
		}
		const bool bProperty = Layer == INDEX_NONE && !bReset && FindFProperty<FProperty>(Instance->GetClass(), FName(*Name.Left(Name.Find(TEXT(".")) == INDEX_NONE ? Name.Len() : Name.Find(TEXT(".")))));
		if (bProperty)
		{
			if (!FClaireonMaterialScript::SetAssetValue(Instance, Text, OutError))
			{
				return Fail();
			}
			++ValuesSet;
			continue;
		}
		TArray<FString> Known;
		for (const FParameter& Each : Parameters)
		{
			const bool bHere = Layer == INDEX_NONE ? Each.Info.Association == GlobalParameter : Each.Info.Index == (Each.Info.Association == BlendParameter ? Layer - 1 : Layer) && Each.Info.Association != GlobalParameter;
			if (bHere && Known.Num() < 60)
			{
				Known.Add((Each.Info.Association == BlendParameter ? TEXT("Blend.") : TEXT("")) + Each.Info.Name.ToString());
			}
		}
		OutError = FString::Printf(TEXT("no parameter '%s' %s. There are: %s"), *Name, Layer == INDEX_NONE ? TEXT("in the material") : TEXT("in this layer"), *FString::Join(Known, TEXT(", ")));
		return Fail();
	}
	return true;
}

FString FClaireonMaterialInstanceScript::Report() const
{
	return FString::Printf(TEXT("%d value(s) set, %d reset, %d layer(s) changed"), ValuesSet, Reset, LayersSet);
}
