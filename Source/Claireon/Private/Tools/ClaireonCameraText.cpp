// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonCameraText.h"

#if WITH_GAMEPLAY_CAMERAS

#include "Build/CameraBuildLog.h"
#include "Core/BaseCameraObject.h"
#include "Core/CameraAsset.h"
#include "Core/CameraNode.h"
#include "Core/CameraObjectInterface.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Core/CameraVariableAssets.h"
#include "Core/ICustomCameraNodeParameterProvider.h"
#include "Core/ObjectTreeGraphObject.h"
#include "Core/ObjectTreeGraphRootObject.h"
#include "UObject/UnrealType.h"

bool FClaireonCameraText::IsCamera(const UObject* Asset)
{
	return Asset->IsA<UCameraAsset>() || Asset->IsA<UBaseCameraObject>();
}

void FClaireonCameraText::CollectInside(UObject* Object, const FString& Path, TMap<UObject*, FString>& Out)
{
	for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
	{
		// The lists of the graphs hold deleted nodes too
		const FArrayProperty* Array = CastField<FArrayProperty>(*It);
		const FObjectProperty* Inner = CastField<FObjectProperty>(Array ? Array->Inner : *It);
		if (!Inner || !Inner->HasAnyPropertyFlags(CPF_InstancedReference) || It->HasMetaData(TEXT("ObjectTreeGraphHidden")))
		{
			continue;
		}
		const FString Name = (Path.IsEmpty() ? FString() : Path + TEXT(".")) + It->GetName();
		const void* Value = It->ContainerPtrToValuePtr<void>(Object);
		const int32 Count = Array ? FScriptArrayHelper(Array, Value).Num() : 1;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			UObject* Child = Inner->GetObjectPropertyValue(Array ? FScriptArrayHelper(Array, Value).GetRawPtr(Index) : Value);
			if (Child && Child->Implements<UObjectTreeGraphObject>() && !Out.Contains(Child))
			{
				const FString ChildPath = Array ? FString::Printf(TEXT("%s[%d]"), *Name, Index) : Name;
				Out.Add(Child, ChildPath);
				CollectInside(Child, ChildPath, Out);
			}
		}
	}
}

TMap<UObject*, FString> FClaireonCameraText::Collect(const UObject* Asset)
{
	TMap<UObject*, FString> Out;
	CollectInside(const_cast<UObject*>(Asset), FString(), Out);
	return Out;
}

FString FClaireonCameraText::WriteParameters(const UObject* Asset)
{
	const UBaseCameraObject* Camera = Cast<UBaseCameraObject>(Asset);
	if (!Camera)
	{
		return FString();
	}
	const TMap<UObject*, FString> Paths = Collect(Asset);
	FString Out;
	const auto WriteOne = [&Paths, &Out](const UCameraObjectInterfaceParameterBase* Parameter, const TCHAR* End)
	{
		const FString* Path = Parameter ? Paths.Find(Parameter->Target) : nullptr;
		if (Path)
		{
			Out += FString::Printf(TEXT("param %s = %s.%s%s\n"), *Parameter->InterfaceParameterName, **Path, *Parameter->TargetPropertyName.ToString(), End);
		}
		else if (Parameter)
		{
			Out += FString::Printf(TEXT("# param %s has no node\n"), *Parameter->InterfaceParameterName);
		}
	};
	for (const UCameraObjectInterfaceBlendableParameter* Parameter : Camera->Interface.BlendableParameters)
	{
		WriteOne(Parameter, Parameter && Parameter->bIsPreBlended ? TEXT(" preblended") : TEXT(""));
	}
	for (const UCameraObjectInterfaceDataParameter* Parameter : Camera->Interface.DataParameters)
	{
		WriteOne(Parameter, TEXT(""));
	}
	return Out;
}

bool FClaireonCameraText::IsParameterLine(const FString& Line)
{
	return Line.StartsWith(TEXT("param ")) || Line.StartsWith(TEXT("del param "));
}

bool FClaireonCameraText::Expose(UBaseCameraObject* Camera, UCameraNode* Node, const FName Property, const FString& Name, FString& OutError)
{
	FCustomCameraNodeParameterInfos Infos;
	if (ICustomCameraNodeParameterProvider* Provider = Cast<ICustomCameraNodeParameterProvider>(Node))
	{
		Provider->GetCustomCameraNodeParameters(Infos);
	}
	FCustomCameraNodeBlendableParameter Blendable;
	FCustomCameraNodeDataParameter Data;
	bool bBlendable = Infos.FindBlendableParameter(Property, Blendable);
	bool bData = !bBlendable && Infos.FindDataParameter(Property, Data);
	const FProperty* Found = bBlendable || bData ? nullptr : Node->GetClass()->FindPropertyByName(Property);

	// Camera parameters and variable references say their type with the variable they take
	const FStructProperty* Struct = CastField<FStructProperty>(Found);
	const FObjectProperty* Variable = Struct ? FindFProperty<FObjectProperty>(Struct->Struct, TEXT("Variable")) : nullptr;
	if (Variable && Variable->PropertyClass->IsChildOf<UCameraVariableAsset>())
	{
		Blendable.ParameterType = Variable->PropertyClass->GetDefaultObject<UCameraVariableAsset>()->GetVariableType();
		bBlendable = true;
	}
	else if (Found && Found->HasMetaData(TEXT("CameraContextData")))
	{
		const FArrayProperty* Array = CastField<FArrayProperty>(Found);
		const FProperty* Value = Array ? Array->Inner : Found;
		Data.ParameterContainerType = Array ? ECameraContextDataContainerType::Array : ECameraContextDataContainerType::None;
		bData = true;
		if (Value->IsA<FNameProperty>())
		{
			Data.ParameterType = ECameraContextDataType::Name;
		}
		else if (Value->IsA<FStrProperty>())
		{
			Data.ParameterType = ECameraContextDataType::String;
		}
		else if (const FEnumProperty* AsEnum = CastField<FEnumProperty>(Value))
		{
			Data.ParameterType = ECameraContextDataType::Enum;
			Data.ParameterTypeObject = AsEnum->GetEnum();
		}
		else if (const FStructProperty* AsStruct = CastField<FStructProperty>(Value))
		{
			Data.ParameterType = ECameraContextDataType::Struct;
			Data.ParameterTypeObject = AsStruct->Struct;
		}
		else if (const FClassProperty* AsClass = CastField<FClassProperty>(Value))
		{
			Data.ParameterType = ECameraContextDataType::Class;
			Data.ParameterTypeObject = AsClass->MetaClass;
		}
		else if (const FObjectProperty* AsObject = CastField<FObjectProperty>(Value))
		{
			Data.ParameterType = ECameraContextDataType::Object;
			Data.ParameterTypeObject = AsObject->PropertyClass;
		}
		else
		{
			bData = false;
		}
	}
	if (!bBlendable && !bData)
	{
		OutError = FString::Printf(TEXT("'%s' of %s cannot be a parameter"), *Property.ToString(), *Node->GetClass()->GetName());
		return false;
	}

	UCameraObjectInterfaceParameterBase* Parameter = nullptr;
	if (bBlendable)
	{
		UCameraObjectInterfaceBlendableParameter* New = NewObject<UCameraObjectInterfaceBlendableParameter>(Camera, NAME_None, RF_Transactional);
		New->ParameterType = Blendable.ParameterType;
		New->BlendableStructType = Blendable.BlendableStructType;
		Camera->Interface.BlendableParameters.Add(New);
		Parameter = New;
	}
	else
	{
		UCameraObjectInterfaceDataParameter* New = NewObject<UCameraObjectInterfaceDataParameter>(Camera, NAME_None, RF_Transactional);
		New->DataType = Data.ParameterType;
		New->DataContainerType = Data.ParameterContainerType;
		New->DataTypeObject = Data.ParameterTypeObject;
		Camera->Interface.DataParameters.Add(New);
		Parameter = New;
	}
	Parameter->InterfaceParameterName = Name;
	Parameter->Target = Node;
	Parameter->TargetPropertyName = Property;
	Parameter->bHasGraphNode = true;
	return true;
}

bool FClaireonCameraText::RunParameterLine(UObject* Asset, const FString& Line, FString& OutError)
{
	UBaseCameraObject* Camera = Cast<UBaseCameraObject>(Asset);
	if (!Camera)
	{
		OutError = TEXT("only a Camera Rig or a Camera Shake has parameters");
		return false;
	}
	FString Name = Line;
	const bool bDelete = Name.RemoveFromStart(TEXT("del "));
	Name.RemoveFromStart(TEXT("param "));
	FString Target;
	Name.Split(TEXT("="), &Name, &Target);
	Name.TrimStartAndEndInline();
	Target.TrimStartAndEndInline();
	const bool bPreBlended = Target.RemoveFromEnd(TEXT(" preblended"));

	// The one with this name goes away, a new one keeps nothing of it
	const auto Named = [&Name](const UCameraObjectInterfaceParameterBase* Parameter)
	{
		return Parameter && Parameter->InterfaceParameterName == Name;
	};
	UCameraObjectInterfaceBlendableParameter* Old = Camera->Interface.FindBlendableParameterByName(Name);
	const int32 Removed = bDelete ? Camera->Interface.BlendableParameters.RemoveAll(Named) + Camera->Interface.DataParameters.RemoveAll(Named) : 0;
	if (bDelete)
	{
		OutError = Removed > 0 ? FString() : FString::Printf(TEXT("there is no param '%s'"), *Name);
		return Removed > 0;
	}

	FString Path;
	FString Property;
	Target.Split(TEXT("."), &Path, &Property, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	UCameraNode* Node = nullptr;
	for (const TPair<UObject*, FString>& Pair : Collect(Asset))
	{
		Node = Pair.Value == Path ? Cast<UCameraNode>(Pair.Key) : Node;
	}
	if (Name.IsEmpty() || !Node)
	{
		OutError = FString::Printf(TEXT("'%s' is not a property of a camera node, a line is like 'param Length = RootNode.Children[0].BoomLength'"), *Target);
		return false;
	}
	const UCameraObjectInterfaceParameterBase* Data = Camera->Interface.FindDataParameterByName(Name);
	const UCameraObjectInterfaceParameterBase* Current = Old ? Old : Data;
	const bool bSame = Current && Current->Target == Node && Current->TargetPropertyName == FName(*Property);
	if (!bSame)
	{
		Camera->Interface.BlendableParameters.RemoveAll(Named);
		Camera->Interface.DataParameters.RemoveAll(Named);
		if (!Expose(Camera, Node, FName(*Property), Name, OutError))
		{
			return false;
		}
		Old = Camera->Interface.FindBlendableParameterByName(Name);
	}
	if (Old)
	{
		Old->Modify();
		Old->bIsPreBlended = bPreBlended;
	}
	return true;
}

FName FClaireonCameraText::GraphOf(const UObject* Asset, const FString& Path)
{
	const bool bTransition = Path.StartsWith(TEXT("EnterTransitions[")) || Path.StartsWith(TEXT("ExitTransitions["));
	if (Asset->IsA<UCameraAsset>())
	{
		return bTransition ? UCameraAsset::SharedTransitionsGraphName : NAME_None;
	}
	return Asset->IsA<UCameraRigAsset>() ? (bTransition ? UCameraRigAsset::TransitionsGraphName : UCameraRigAsset::NodeTreeGraphName) : FName(TEXT("Shake"));
}

int32 FClaireonCameraText::HeightOf(const UObject* Object)
{
	// A graph node has a pin for each parameter and each child
	int32 Pins = 0;
	for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
	{
		const FStructProperty* Struct = CastField<FStructProperty>(*It);
		const FArrayProperty* Array = CastField<FArrayProperty>(*It);
		const bool bChildren = Array && Array->Inner->HasAnyPropertyFlags(CPF_InstancedReference);
		Pins += bChildren ? FScriptArrayHelper(Array, Array->ContainerPtrToValuePtr<void>(Object)).Num()
			: It->HasAnyPropertyFlags(CPF_InstancedReference) || (Struct && Struct->Struct->FindPropertyByName(TEXT("Variable"))) ? 1 : 0;
	}
	return 80 + Pins * 26;
}

void FClaireonCameraText::UpdateGraphs(UObject* Asset, const TMap<UObject*, FString>& Before)
{
	IObjectTreeGraphRootObject* Root = Cast<IObjectTreeGraphRootObject>(Asset);
	const TMap<UObject*, FString> After = Collect(Asset);
	TMap<FName, TSet<UObject*>> Lists;
	for (const TMap<UObject*, FString>& Map : {Before, After})
	{
		for (const TPair<UObject*, FString>& Pair : Map)
		{
			const FName Graph = GraphOf(Asset, Pair.Value);
			if (!Lists.Contains(Graph))
			{
				Root->GetConnectableObjects(Graph, Lists.Add(Graph));
			}
		}
	}
	for (const TPair<UObject*, FString>& Pair : Before)
	{
		const FName Graph = GraphOf(Asset, Pair.Value);
		if (!After.Contains(Pair.Key) && Lists[Graph].Contains(Pair.Key))
		{
			Root->RemoveConnectableObject(Graph, Pair.Key);
		}
	}

	// A parent comes before its children in the map
	TMap<FName, TMap<int32, int32>> Bottoms;
	const auto Bottom = [&Bottoms](const FName Graph, const int32 X) -> int32&
	{
		return Bottoms.FindOrAdd(Graph).FindOrAdd(FMath::RoundToInt32(X / 400.0), MIN_int32);
	};
	for (const TPair<UObject*, FString>& Pair : After)
	{
		const FName Graph = GraphOf(Asset, Pair.Value);
		if (Before.Contains(Pair.Key) && !Graph.IsNone())
		{
			int32 X = 0;
			int32 Y = 0;
			Cast<IObjectTreeGraphObject>(Pair.Key)->GetGraphNodePosition(Graph, X, Y);
			int32& Last = Bottom(Graph, X);
			Last = FMath::Max(Last, Y + HeightOf(Pair.Key));
		}
	}
	for (const TPair<UObject*, FString>& Pair : After)
	{
		const FName Graph = GraphOf(Asset, Pair.Value);
		if (Before.Contains(Pair.Key) || Graph.IsNone())
		{
			continue;
		}
		if (Pair.Key->GetOuter() != Asset)
		{
			// The editor keeps all nodes directly in the asset
			Pair.Key->Rename(nullptr, Asset, REN_DontCreateRedirectors | REN_DoNotDirty);
		}
		if (!Lists[Graph].Contains(Pair.Key))
		{
			Root->AddConnectableObject(Graph, Pair.Key);
		}
		FString ParentPath;
		const bool bInside = Pair.Value.Split(TEXT("."), &ParentPath, nullptr, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		UObject* const* Parent = bInside ? After.FindKey(ParentPath) : nullptr;
		int32 X = 0;
		int32 Y = 0;
		Cast<IObjectTreeGraphObject>(Parent ? *Parent : Asset)->GetGraphNodePosition(Graph, X, Y);
		X += 400;
		int32& Last = Bottom(Graph, X);
		Y = FMath::Max(Y, Last == MIN_int32 ? Y : Last + 40);
		Last = Y + HeightOf(Pair.Key);
		Cast<IObjectTreeGraphObject>(Pair.Key)->OnGraphNodeMoved(Graph, X, Y, false);
	}
}

FString FClaireonCameraText::Build(UObject* Asset)
{
	UE::Cameras::FCameraBuildLog Log;
	if (UCameraAsset* Camera = Cast<UCameraAsset>(Asset))
	{
		Camera->BuildCamera(Log);
	}
	else if (UCameraRigAsset* Rig = Cast<UCameraRigAsset>(Asset))
	{
		Rig->BuildCameraRig(Log);
	}
	else if (UCameraShakeAsset* Shake = Cast<UCameraShakeAsset>(Asset))
	{
		Shake->BuildCameraShake(Log);
	}
	FString Out;
	for (const UE::Cameras::FCameraBuildLogMessage& Message : Log.GetMessages())
	{
		if (Message.Severity <= EMessageSeverity::Warning)
		{
			Out += TEXT(", build: ") + Message.ToString();
		}
	}
	return Out;
}

#else

bool FClaireonCameraText::IsCamera(const UObject* Asset)
{
	return false;
}

FString FClaireonCameraText::WriteParameters(const UObject* Asset)
{
	return FString();
}

bool FClaireonCameraText::IsParameterLine(const FString& Line)
{
	return false;
}

bool FClaireonCameraText::RunParameterLine(UObject* Asset, const FString& Line, FString& OutError)
{
	return false;
}

TMap<UObject*, FString> FClaireonCameraText::Collect(const UObject* Asset)
{
	return {};
}

void FClaireonCameraText::UpdateGraphs(UObject* Asset, const TMap<UObject*, FString>& Before)
{
}

FString FClaireonCameraText::Build(UObject* Asset)
{
	return FString();
}

#endif
