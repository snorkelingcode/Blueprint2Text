// BlueprintIntrospectionBFL.h
// Editor-only utility exposing Blueprint internals to Python:
//   - Read event graph nodes (type, title, connections)
//   - Read SCS component hierarchy (names, types, mesh/groom refs)
//   - Swap skeletal mesh / groom asset on named SCS components
//   - Read/write material overrides on SCS components
//   - Full JSON dump in the Node2Text schema (DumpBlueprintJSONByPath)

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "BlueprintIntrospectionBFL.generated.h"

USTRUCT(BlueprintType)
struct FBPNodeInfo
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FString NodeType;

    UPROPERTY(BlueprintReadOnly)
    FString NodeTitle;

    UPROPERTY(BlueprintReadOnly)
    FString NodeComment;

    UPROPERTY(BlueprintReadOnly)
    int32 NodePosX = 0;

    UPROPERTY(BlueprintReadOnly)
    int32 NodePosY = 0;
};

USTRUCT(BlueprintType)
struct FBPComponentInfo
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FString VariableName;

    UPROPERTY(BlueprintReadOnly)
    FString ComponentClass;

    UPROPERTY(BlueprintReadOnly)
    FString ParentVariableName;

    UPROPERTY(BlueprintReadOnly)
    FString MeshAssetPath;

    UPROPERTY(BlueprintReadOnly)
    FString GroomAssetPath;

    UPROPERTY(BlueprintReadOnly)
    FString GroomBindingPath;

    UPROPERTY(BlueprintReadOnly)
    FString AnimClassPath;

    UPROPERTY(BlueprintReadOnly)
    TArray<FString> MaterialOverrides;

    UPROPERTY(BlueprintReadOnly)
    FVector RelativeLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly)
    FRotator RelativeRotation = FRotator::ZeroRotator;

    UPROPERTY(BlueprintReadOnly)
    FVector RelativeScale = FVector::OneVector;

    /** SpringArm only: target arm length */
    UPROPERTY(BlueprintReadOnly)
    float ArmLength = 0.f;

    /** SpringArm only: use pawn control rotation */
    UPROPERTY(BlueprintReadOnly)
    bool bUsePawnControlRotation = false;
};

UCLASS()
class NODE2TEXTDUMPER_API UBlueprintIntrospectionBFL : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    // -----------------------------------------------------------------------
    // Graph reading
    // -----------------------------------------------------------------------

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static TArray<FBPNodeInfo> GetEventGraphNodes(UBlueprint* Blueprint);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static TArray<FBPNodeInfo> GetGraphNodes(UBlueprint* Blueprint, const FString& GraphName);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static TArray<FString> GetGraphNames(UBlueprint* Blueprint);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static TArray<FString> GetVariableNames(UBlueprint* Blueprint);

    // -----------------------------------------------------------------------
    // Graph copy/paste
    // -----------------------------------------------------------------------

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static FString ExportEventGraph(UBlueprint* Blueprint);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static FString ExportGraph(UBlueprint* Blueprint, const FString& GraphName);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool ImportIntoEventGraph(UBlueprint* Blueprint, const FString& NodesText);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool ClearEventGraph(UBlueprint* Blueprint);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static int32 CopyVariables(UBlueprint* SourceBP, UBlueprint* TargetBP);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static int32 CopyFunctionGraphs(UBlueprint* SourceBP, UBlueprint* TargetBP);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static void RefreshAllNodes(UBlueprint* Blueprint);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static int32 CopySCSNodes(UBlueprint* SourceBP, UBlueprint* TargetBP);

    // -----------------------------------------------------------------------
    // SCS component reading
    // -----------------------------------------------------------------------

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static TArray<FBPComponentInfo> GetSCSComponents(UBlueprint* Blueprint);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static FString GetComponentMeshPath(UBlueprint* Blueprint, const FString& ComponentName);

    // -----------------------------------------------------------------------
    // SCS component writing
    // -----------------------------------------------------------------------

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetComponentSkeletalMesh(UBlueprint* Blueprint, const FString& ComponentName, USkeletalMesh* NewMesh);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetComponentGroomAsset(UBlueprint* Blueprint, const FString& ComponentName, UObject* NewGroomAsset);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetComponentMaterialOverride(UBlueprint* Blueprint, const FString& ComponentName, int32 SlotIndex, UMaterialInterface* NewMaterial);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetComponentGroomBinding(UBlueprint* Blueprint, const FString& ComponentName, UObject* NewBinding);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetComponentAnimClass(UBlueprint* Blueprint, const FString& ComponentName, UClass* NewAnimClass);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetSCSNodeParent(UBlueprint* Blueprint, const FString& ChildName, const FString& ParentName);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool AttachSCSNodeToNative(UBlueprint* Blueprint, const FString& ChildName, const FString& NativeComponentName);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetComponentTransform(UBlueprint* Blueprint, const FString& ComponentName,
        FVector Location, FRotator Rotation, FVector Scale);

    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static bool SetComponentTransformExplicit(UBlueprint* Blueprint, const FString& ComponentName,
        FVector Location, float Pitch, float Yaw, float Roll, FVector Scale);

    // -----------------------------------------------------------------------
    // Full JSON dump (Node2Text schema)
    // -----------------------------------------------------------------------

    /** Produce a complete JSON dump of a Blueprint following the Node2Text schema. */
    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static FString DumpBlueprintJSON(UBlueprint* Blueprint);

    /** Convenience: load a Blueprint by package path, dump JSON, and write it to disk.
     *  Returns the absolute file path written (or empty on failure). */
    UFUNCTION(BlueprintCallable, Category = "Node2Text|BP Introspection")
    static FString DumpBlueprintJSONByPath(const FString& BlueprintPath, const FString& OutDir);

private:
    /** Find an SCS node by variable name. */
    static USCS_Node* FindSCSNode(UBlueprint* Blueprint, const FString& ComponentName);
};
