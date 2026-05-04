// BlueprintIntrospectionBFL.cpp

#include "BlueprintIntrospectionBFL.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "K2Node.h"
#include "K2Node_Event.h"
#include "K2Node_CallFunction.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_Variable.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "EdGraphSchema_K2.h"
#include "EdGraphNode_Comment.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"
#include "Animation/AnimBlueprint.h"
#include "Engine/TimelineTemplate.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"

// -----------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------

USCS_Node* UBlueprintIntrospectionBFL::FindSCSNode(UBlueprint* Blueprint, const FString& ComponentName)
{
    if (!Blueprint || !Blueprint->SimpleConstructionScript)
    {
        return nullptr;
    }

    const TArray<USCS_Node*>& AllNodes = Blueprint->SimpleConstructionScript->GetAllNodes();
    for (USCS_Node* Node : AllNodes)
    {
        if (Node && Node->GetVariableName().ToString() == ComponentName)
        {
            return Node;
        }
    }
    return nullptr;
}

// -----------------------------------------------------------------------
// Graph reading
// -----------------------------------------------------------------------

TArray<FString> UBlueprintIntrospectionBFL::GetGraphNames(UBlueprint* Blueprint)
{
    TArray<FString> Result;
    if (!Blueprint) return Result;

    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        Result.Add(Graph->GetName());
    }
    for (UEdGraph* Graph : Blueprint->FunctionGraphs)
    {
        Result.Add(Graph->GetName());
    }
    return Result;
}

TArray<FBPNodeInfo> UBlueprintIntrospectionBFL::GetEventGraphNodes(UBlueprint* Blueprint)
{
    TArray<FBPNodeInfo> Result;
    if (!Blueprint) return Result;

    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        if (Graph->GetName() == TEXT("EventGraph"))
        {
            return GetGraphNodes(Blueprint, TEXT("EventGraph"));
        }
    }
    // If no "EventGraph", return first ubergraph
    if (Blueprint->UbergraphPages.Num() > 0)
    {
        return GetGraphNodes(Blueprint, Blueprint->UbergraphPages[0]->GetName());
    }
    return Result;
}

TArray<FBPNodeInfo> UBlueprintIntrospectionBFL::GetGraphNodes(UBlueprint* Blueprint, const FString& GraphName)
{
    TArray<FBPNodeInfo> Result;
    if (!Blueprint) return Result;

    UEdGraph* TargetGraph = nullptr;

    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        if (Graph->GetName() == GraphName)
        {
            TargetGraph = Graph;
            break;
        }
    }
    if (!TargetGraph)
    {
        for (UEdGraph* Graph : Blueprint->FunctionGraphs)
        {
            if (Graph->GetName() == GraphName)
            {
                TargetGraph = Graph;
                break;
            }
        }
    }
    if (!TargetGraph) return Result;

    for (UEdGraphNode* Node : TargetGraph->Nodes)
    {
        FBPNodeInfo Info;
        Info.NodeType = Node->GetClass()->GetName();
        Info.NodeTitle = Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
        Info.NodeComment = Node->NodeComment;
        Info.NodePosX = Node->NodePosX;
        Info.NodePosY = Node->NodePosY;
        Result.Add(Info);
    }

    return Result;
}

TArray<FString> UBlueprintIntrospectionBFL::GetVariableNames(UBlueprint* Blueprint)
{
    TArray<FString> Result;
    if (!Blueprint) return Result;

    for (const FBPVariableDescription& Var : Blueprint->NewVariables)
    {
        Result.Add(Var.VarName.ToString());
    }
    return Result;
}

// -----------------------------------------------------------------------
// Graph copy/paste
// -----------------------------------------------------------------------

FString UBlueprintIntrospectionBFL::ExportEventGraph(UBlueprint* Blueprint)
{
    if (!Blueprint) return FString();

    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        if (Graph->GetName() == TEXT("EventGraph"))
        {
            return ExportGraph(Blueprint, TEXT("EventGraph"));
        }
    }
    if (Blueprint->UbergraphPages.Num() > 0)
    {
        return ExportGraph(Blueprint, Blueprint->UbergraphPages[0]->GetName());
    }
    return FString();
}

FString UBlueprintIntrospectionBFL::ExportGraph(UBlueprint* Blueprint, const FString& GraphName)
{
    if (!Blueprint) return FString();

    UEdGraph* TargetGraph = nullptr;
    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        if (Graph->GetName() == GraphName) { TargetGraph = Graph; break; }
    }
    if (!TargetGraph)
    {
        for (UEdGraph* Graph : Blueprint->FunctionGraphs)
        {
            if (Graph->GetName() == GraphName) { TargetGraph = Graph; break; }
        }
    }
    if (!TargetGraph || TargetGraph->Nodes.Num() == 0) return FString();

    TSet<UObject*> NodesToExport;
    for (UEdGraphNode* Node : TargetGraph->Nodes)
    {
        NodesToExport.Add(Node);
    }

    FString ExportedText;
    FEdGraphUtilities::ExportNodesToText(NodesToExport, ExportedText);
    return ExportedText;
}

bool UBlueprintIntrospectionBFL::ImportIntoEventGraph(UBlueprint* Blueprint, const FString& NodesText)
{
    if (!Blueprint || NodesText.IsEmpty()) return false;

    UEdGraph* EventGraph = nullptr;
    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        if (Graph->GetName() == TEXT("EventGraph"))
        {
            EventGraph = Graph;
            break;
        }
    }
    if (!EventGraph && Blueprint->UbergraphPages.Num() > 0)
    {
        EventGraph = Blueprint->UbergraphPages[0];
    }
    if (!EventGraph) return false;

    TSet<UEdGraphNode*> PastedNodes;
    FEdGraphUtilities::ImportNodesFromText(EventGraph, NodesText, PastedNodes);

    // Notify the blueprint that nodes were added
    for (UEdGraphNode* Node : PastedNodes)
    {
        Node->GetGraph()->NotifyGraphChanged();
    }

    Blueprint->Modify();
    return PastedNodes.Num() > 0;
}

bool UBlueprintIntrospectionBFL::ClearEventGraph(UBlueprint* Blueprint)
{
    if (!Blueprint) return false;

    UEdGraph* EventGraph = nullptr;
    for (UEdGraph* Graph : Blueprint->UbergraphPages)
    {
        if (Graph->GetName() == TEXT("EventGraph"))
        {
            EventGraph = Graph;
            break;
        }
    }
    if (!EventGraph) return false;

    // Remove all nodes except the default event nodes that UE auto-creates
    TArray<UEdGraphNode*> NodesToRemove;
    for (UEdGraphNode* Node : EventGraph->Nodes)
    {
        NodesToRemove.Add(Node);
    }

    for (UEdGraphNode* Node : NodesToRemove)
    {
        EventGraph->RemoveNode(Node);
    }

    Blueprint->Modify();
    return true;
}

int32 UBlueprintIntrospectionBFL::CopyVariables(UBlueprint* SourceBP, UBlueprint* TargetBP)
{
    if (!SourceBP || !TargetBP) return 0;

    int32 Count = 0;
    for (const FBPVariableDescription& SrcVar : SourceBP->NewVariables)
    {
        // Skip if variable already exists
        bool bExists = false;
        for (const FBPVariableDescription& TgtVar : TargetBP->NewVariables)
        {
            if (TgtVar.VarName == SrcVar.VarName)
            {
                bExists = true;
                break;
            }
        }
        if (!bExists)
        {
            TargetBP->NewVariables.Add(SrcVar);
            Count++;
        }
    }

    if (Count > 0)
    {
        TargetBP->Modify();
    }
    return Count;
}

int32 UBlueprintIntrospectionBFL::CopyFunctionGraphs(UBlueprint* SourceBP, UBlueprint* TargetBP)
{
    if (!SourceBP || !TargetBP) return 0;

    int32 Count = 0;
    for (UEdGraph* SrcGraph : SourceBP->FunctionGraphs)
    {
        // Skip UserConstructionScript (auto-generated)
        if (SrcGraph->GetName() == TEXT("UserConstructionScript")) continue;

        // Skip if already exists
        bool bExists = false;
        for (UEdGraph* TgtGraph : TargetBP->FunctionGraphs)
        {
            if (TgtGraph->GetName() == SrcGraph->GetName())
            {
                bExists = true;
                break;
            }
        }
        if (bExists) continue;

        // Export from source, create new graph in target, import
        TSet<UObject*> NodesToExport;
        for (UEdGraphNode* Node : SrcGraph->Nodes)
        {
            NodesToExport.Add(Node);
        }
        FString ExportedText;
        FEdGraphUtilities::ExportNodesToText(NodesToExport, ExportedText);

        // Create the function graph in target
        UEdGraph* NewGraph = FBlueprintEditorUtils::CreateNewGraph(
            TargetBP, FName(*SrcGraph->GetName()), UEdGraph::StaticClass(), SrcGraph->Schema ? SrcGraph->Schema->GetClass() : nullptr);

        if (NewGraph)
        {
            TargetBP->FunctionGraphs.Add(NewGraph);

            TSet<UEdGraphNode*> PastedNodes;
            FEdGraphUtilities::ImportNodesFromText(NewGraph, ExportedText, PastedNodes);
            Count++;
        }
    }

    if (Count > 0)
    {
        TargetBP->Modify();
    }
    return Count;
}

void UBlueprintIntrospectionBFL::RefreshAllNodes(UBlueprint* Blueprint)
{
    if (!Blueprint) return;
    FBlueprintEditorUtils::RefreshAllNodes(Blueprint);
    Blueprint->Modify();
}

int32 UBlueprintIntrospectionBFL::CopySCSNodes(UBlueprint* SourceBP, UBlueprint* TargetBP)
{
    if (!SourceBP || !TargetBP) return 0;
    if (!SourceBP->SimpleConstructionScript || !TargetBP->SimpleConstructionScript) return 0;

    USimpleConstructionScript* SrcSCS = SourceBP->SimpleConstructionScript;
    USimpleConstructionScript* TgtSCS = TargetBP->SimpleConstructionScript;

    const TArray<USCS_Node*>& SrcNodes = SrcSCS->GetAllNodes();
    const TArray<USCS_Node*>& TgtNodes = TgtSCS->GetAllNodes();

    // Build set of existing variable names in target
    TSet<FName> ExistingNames;
    for (USCS_Node* Node : TgtNodes)
    {
        if (Node)
        {
            ExistingNames.Add(Node->GetVariableName());
        }
    }

    // First pass: create all missing nodes (without parent relationships)
    TMap<FName, USCS_Node*> NewNodeMap; // SrcVarName -> new TgtNode
    int32 Count = 0;

    for (USCS_Node* SrcNode : SrcNodes)
    {
        if (!SrcNode || !SrcNode->ComponentTemplate) continue;

        FName VarName = SrcNode->GetVariableName();
        if (ExistingNames.Contains(VarName)) continue;

        // Create a new SCS node by duplicating the source's component template
        USCS_Node* NewNode = TgtSCS->CreateNode(
            SrcNode->ComponentTemplate->GetClass(),
            VarName
        );

        if (!NewNode) continue;

        // Copy all properties from source component template to new one
        if (NewNode->ComponentTemplate && SrcNode->ComponentTemplate)
        {
            UEngine::CopyPropertiesForUnrelatedObjects(
                SrcNode->ComponentTemplate,
                NewNode->ComponentTemplate
            );
        }

        // Copy attachment info
        NewNode->AttachToName = SrcNode->AttachToName;

        NewNodeMap.Add(VarName, NewNode);
        Count++;
    }

    // Second pass: set up parent-child relationships
    for (USCS_Node* SrcNode : SrcNodes)
    {
        if (!SrcNode) continue;
        FName VarName = SrcNode->GetVariableName();
        USCS_Node** NewNodePtr = NewNodeMap.Find(VarName);
        if (!NewNodePtr) continue;
        USCS_Node* NewNode = *NewNodePtr;

        // Find the parent in the source
        USCS_Node* SrcParent = nullptr;
        for (USCS_Node* PotentialParent : SrcNodes)
        {
            if (PotentialParent && PotentialParent->ChildNodes.Contains(SrcNode))
            {
                SrcParent = PotentialParent;
                break;
            }
        }

        if (SrcParent)
        {
            FName ParentVarName = SrcParent->GetVariableName();

            // Check if parent exists in target (either existing or newly created)
            USCS_Node* TgtParent = nullptr;

            // Look in existing target nodes
            for (USCS_Node* TgtNode : TgtNodes)
            {
                if (TgtNode && TgtNode->GetVariableName() == ParentVarName)
                {
                    TgtParent = TgtNode;
                    break;
                }
            }

            // Look in newly created nodes
            if (!TgtParent)
            {
                USCS_Node** NewParentPtr = NewNodeMap.Find(ParentVarName);
                if (NewParentPtr)
                {
                    TgtParent = *NewParentPtr;
                }
            }

            if (TgtParent)
            {
                TgtParent->AddChildNode(NewNode);
            }
            else
            {
                // Parent not found — attach to default scene root
                TgtSCS->AddNode(NewNode);
            }
        }
        else
        {
            // No parent in source — it's a root-level node or attached to native component
            if (SrcNode->ParentComponentOrVariableName != NAME_None)
            {
                // Attached to a native component (e.g. CollisionCylinder, CharacterMesh0)
                NewNode->ParentComponentOrVariableName = SrcNode->ParentComponentOrVariableName;
                NewNode->ParentComponentOwnerClassName = SrcNode->ParentComponentOwnerClassName;
                TgtSCS->AddNode(NewNode);
            }
            else
            {
                TgtSCS->AddNode(NewNode);
            }
        }
    }

    if (Count > 0)
    {
        TargetBP->Modify();
    }

    return Count;
}

// -----------------------------------------------------------------------
// SCS component reading
// -----------------------------------------------------------------------

TArray<FBPComponentInfo> UBlueprintIntrospectionBFL::GetSCSComponents(UBlueprint* Blueprint)
{
    TArray<FBPComponentInfo> Result;
    if (!Blueprint || !Blueprint->SimpleConstructionScript) return Result;

    const TArray<USCS_Node*>& AllNodes = Blueprint->SimpleConstructionScript->GetAllNodes();

    for (USCS_Node* Node : AllNodes)
    {
        if (!Node || !Node->ComponentTemplate) continue;

        FBPComponentInfo Info;
        Info.VariableName = Node->GetVariableName().ToString();
        Info.ComponentClass = Node->ComponentTemplate->GetClass()->GetName();

        // Parent
        if (Node->ParentComponentOrVariableName != NAME_None)
        {
            Info.ParentVariableName = Node->ParentComponentOrVariableName.ToString();
        }
        else
        {
            // Check if it's a root node or attached to another SCS node
            for (USCS_Node* PotentialParent : AllNodes)
            {
                if (PotentialParent && PotentialParent->ChildNodes.Contains(Node))
                {
                    Info.ParentVariableName = PotentialParent->GetVariableName().ToString();
                    break;
                }
            }
        }

        // SkeletalMeshComponent
        if (USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(Node->ComponentTemplate))
        {
            if (USkeletalMesh* Mesh = SkelComp->GetSkeletalMeshAsset())
            {
                Info.MeshAssetPath = Mesh->GetPathName();
            }
            if (SkelComp->AnimClass)
            {
                Info.AnimClassPath = SkelComp->AnimClass->GetPathName();
            }
            // Material overrides
            for (int32 i = 0; i < SkelComp->OverrideMaterials.Num(); ++i)
            {
                if (SkelComp->OverrideMaterials[i])
                {
                    Info.MaterialOverrides.Add(FString::Printf(TEXT("[%d] %s"), i, *SkelComp->OverrideMaterials[i]->GetPathName()));
                }
            }
        }

        // GroomComponent (accessed generically to avoid hard dependency on HairStrandsCore)
        if (Node->ComponentTemplate->GetClass()->GetName().Contains(TEXT("GroomComponent")))
        {
            // Use reflection to get GroomAsset
            if (FProperty* GroomProp = Node->ComponentTemplate->GetClass()->FindPropertyByName(TEXT("GroomAsset")))
            {
                if (FObjectProperty* ObjProp = CastField<FObjectProperty>(GroomProp))
                {
                    UObject* GroomAsset = ObjProp->GetObjectPropertyValue_InContainer(Node->ComponentTemplate);
                    if (GroomAsset)
                    {
                        Info.GroomAssetPath = GroomAsset->GetPathName();
                    }
                }
            }
            // Use reflection to get BindingAsset
            if (FProperty* BindingProp = Node->ComponentTemplate->GetClass()->FindPropertyByName(TEXT("BindingAsset")))
            {
                if (FObjectProperty* ObjProp = CastField<FObjectProperty>(BindingProp))
                {
                    UObject* BindingAsset = ObjProp->GetObjectPropertyValue_InContainer(Node->ComponentTemplate);
                    if (BindingAsset)
                    {
                        Info.GroomBindingPath = BindingAsset->GetPathName();
                    }
                }
            }
        }

        // Read transform from SceneComponent templates
        if (USceneComponent* SceneComp = Cast<USceneComponent>(Node->ComponentTemplate))
        {
            Info.RelativeLocation = SceneComp->GetRelativeLocation();
            Info.RelativeRotation = SceneComp->GetRelativeRotation();
            Info.RelativeScale = SceneComp->GetRelativeScale3D();
        }

        // SpringArm-specific properties
        if (Node->ComponentTemplate->GetClass()->GetName().Contains(TEXT("SpringArmComponent")))
        {
            if (FProperty* ArmProp = Node->ComponentTemplate->GetClass()->FindPropertyByName(TEXT("TargetArmLength")))
            {
                if (FFloatProperty* FloatProp = CastField<FFloatProperty>(ArmProp))
                {
                    Info.ArmLength = FloatProp->GetPropertyValue_InContainer(Node->ComponentTemplate);
                }
            }
            if (FProperty* PawnRotProp = Node->ComponentTemplate->GetClass()->FindPropertyByName(TEXT("bUsePawnControlRotation")))
            {
                if (FBoolProperty* BoolProp = CastField<FBoolProperty>(PawnRotProp))
                {
                    Info.bUsePawnControlRotation = BoolProp->GetPropertyValue_InContainer(Node->ComponentTemplate);
                }
            }
        }

        Result.Add(Info);
    }

    return Result;
}

FString UBlueprintIntrospectionBFL::GetComponentMeshPath(UBlueprint* Blueprint, const FString& ComponentName)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return FString();

    if (USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(Node->ComponentTemplate))
    {
        if (USkeletalMesh* Mesh = SkelComp->GetSkeletalMeshAsset())
        {
            return Mesh->GetPathName();
        }
    }
    return FString();
}

// -----------------------------------------------------------------------
// SCS component writing
// -----------------------------------------------------------------------

bool UBlueprintIntrospectionBFL::SetComponentSkeletalMesh(UBlueprint* Blueprint, const FString& ComponentName, USkeletalMesh* NewMesh)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return false;

    USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(Node->ComponentTemplate);
    if (!SkelComp) return false;

    SkelComp->SetSkeletalMeshAsset(NewMesh);
    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::SetComponentGroomAsset(UBlueprint* Blueprint, const FString& ComponentName, UObject* NewGroomAsset)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return false;

    FProperty* GroomProp = Node->ComponentTemplate->GetClass()->FindPropertyByName(TEXT("GroomAsset"));
    if (!GroomProp) return false;

    FObjectProperty* ObjProp = CastField<FObjectProperty>(GroomProp);
    if (!ObjProp) return false;

    ObjProp->SetObjectPropertyValue_InContainer(Node->ComponentTemplate, NewGroomAsset);
    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::SetComponentGroomBinding(UBlueprint* Blueprint, const FString& ComponentName, UObject* NewBinding)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return false;

    FProperty* BindingProp = Node->ComponentTemplate->GetClass()->FindPropertyByName(TEXT("BindingAsset"));
    if (!BindingProp) return false;

    FObjectProperty* ObjProp = CastField<FObjectProperty>(BindingProp);
    if (!ObjProp) return false;

    ObjProp->SetObjectPropertyValue_InContainer(Node->ComponentTemplate, NewBinding);
    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::SetComponentMaterialOverride(UBlueprint* Blueprint, const FString& ComponentName, int32 SlotIndex, UMaterialInterface* NewMaterial)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return false;

    USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(Node->ComponentTemplate);
    if (!SkelComp) return false;

    if (SlotIndex < 0) return false;

    // Grow the array if needed
    while (SkelComp->OverrideMaterials.Num() <= SlotIndex)
    {
        SkelComp->OverrideMaterials.Add(nullptr);
    }

    SkelComp->OverrideMaterials[SlotIndex] = NewMaterial;
    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::SetComponentAnimClass(UBlueprint* Blueprint, const FString& ComponentName, UClass* NewAnimClass)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return false;

    USkeletalMeshComponent* SkelComp = Cast<USkeletalMeshComponent>(Node->ComponentTemplate);
    if (!SkelComp) return false;

    SkelComp->AnimClass = NewAnimClass;
    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::SetSCSNodeParent(UBlueprint* Blueprint, const FString& ChildName, const FString& ParentName)
{
    if (!Blueprint || !Blueprint->SimpleConstructionScript) return false;

    USCS_Node* ChildNode = FindSCSNode(Blueprint, ChildName);
    USCS_Node* ParentNode = FindSCSNode(Blueprint, ParentName);

    if (!ChildNode) return false;
    if (!ParentNode) return false;

    USimpleConstructionScript* SCS = Blueprint->SimpleConstructionScript;

    // Remove child from its current parent
    for (USCS_Node* Node : SCS->GetAllNodes())
    {
        if (Node && Node->ChildNodes.Contains(ChildNode))
        {
            Node->ChildNodes.Remove(ChildNode);
            break;
        }
    }
    // Also remove from root nodes if it's there
    SCS->RemoveNode(ChildNode, /*bMarkAsModified=*/false);

    // Add as child of new parent
    ParentNode->AddChildNode(ChildNode);

    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::AttachSCSNodeToNative(UBlueprint* Blueprint, const FString& ChildName, const FString& NativeComponentName)
{
    if (!Blueprint || !Blueprint->SimpleConstructionScript) return false;
    if (!Blueprint->GeneratedClass) return false;

    USCS_Node* ChildNode = FindSCSNode(Blueprint, ChildName);
    if (!ChildNode) return false;

    USimpleConstructionScript* SCS = Blueprint->SimpleConstructionScript;

    // Find the native component on the CDO
    UObject* CDO = Blueprint->GeneratedClass->GetDefaultObject();
    if (!CDO) return false;

    USceneComponent* NativeComp = nullptr;
    AActor* ActorCDO = Cast<AActor>(CDO);
    if (ActorCDO)
    {
        TArray<UActorComponent*> Components;
        ActorCDO->GetComponents(Components);
        for (UActorComponent* Comp : Components)
        {
            if (Comp && Comp->GetFName() == FName(*NativeComponentName))
            {
                NativeComp = Cast<USceneComponent>(Comp);
                break;
            }
        }
    }

    if (!NativeComp) return false;

    // Remove child from its current parent (SCS node or root list)
    const TArray<USCS_Node*> AllNodes = SCS->GetAllNodes();
    for (USCS_Node* Node : AllNodes)
    {
        if (Node && Node != ChildNode && Node->ChildNodes.Contains(ChildNode))
        {
            Node->ChildNodes.Remove(ChildNode);
            break;
        }
    }
    SCS->RemoveNode(ChildNode, /*bMarkAsModified=*/false);

    // Use the proper SetParent(USceneComponent*) which sets bIsParentComponentNative=true
    ChildNode->SetParent(NativeComp);
    SCS->AddNode(ChildNode);

    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::SetComponentTransform(UBlueprint* Blueprint, const FString& ComponentName,
    FVector Location, FRotator Rotation, FVector Scale)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return false;

    USceneComponent* SceneComp = Cast<USceneComponent>(Node->ComponentTemplate);
    if (!SceneComp) return false;

    SceneComp->SetRelativeLocation_Direct(Location);
    SceneComp->SetRelativeRotation_Direct(Rotation);
    SceneComp->SetRelativeScale3D_Direct(Scale);
    Blueprint->Modify();
    return true;
}

bool UBlueprintIntrospectionBFL::SetComponentTransformExplicit(UBlueprint* Blueprint, const FString& ComponentName,
    FVector Location, float Pitch, float Yaw, float Roll, FVector Scale)
{
    USCS_Node* Node = FindSCSNode(Blueprint, ComponentName);
    if (!Node || !Node->ComponentTemplate) return false;

    USceneComponent* SceneComp = Cast<USceneComponent>(Node->ComponentTemplate);
    if (!SceneComp) return false;

    SceneComp->SetRelativeLocation_Direct(Location);
    SceneComp->SetRelativeRotation_Direct(FRotator(Pitch, Yaw, Roll));
    SceneComp->SetRelativeScale3D_Direct(Scale);
    Blueprint->Modify();
    return true;
}

// =======================================================================
// Full JSON dump (Node2Text schema)
// =======================================================================
namespace
{
    using FJsonObj = TSharedPtr<FJsonObject>;
    using FJsonVal = TSharedPtr<FJsonValue>;

    FString PathOrEmpty(const UObject* Obj)
    {
        return Obj ? Obj->GetPathName() : FString();
    }

    FJsonObj EncodePinType(const FEdGraphPinType& Type)
    {
        FJsonObj Obj = MakeShared<FJsonObject>();
        Obj->SetStringField(TEXT("category"), Type.PinCategory.ToString());
        Obj->SetStringField(TEXT("subCategory"), Type.PinSubCategory.ToString());
        if (Type.PinSubCategoryObject.IsValid())
        {
            Obj->SetStringField(TEXT("subCategoryObject"), Type.PinSubCategoryObject->GetPathName());
        }
        const TCHAR* Container = TEXT("single");
        switch (Type.ContainerType)
        {
            case EPinContainerType::Array: Container = TEXT("array"); break;
            case EPinContainerType::Set:   Container = TEXT("set");   break;
            case EPinContainerType::Map:   Container = TEXT("map");   break;
            default: break;
        }
        Obj->SetStringField(TEXT("container"), Container);
        Obj->SetBoolField(TEXT("isReference"), Type.bIsReference);
        Obj->SetBoolField(TEXT("isConst"), Type.bIsConst);
        // For maps, include value type
        if (Type.ContainerType == EPinContainerType::Map)
        {
            FJsonObj Val = MakeShared<FJsonObject>();
            Val->SetStringField(TEXT("category"), Type.PinValueType.TerminalCategory.ToString());
            Val->SetStringField(TEXT("subCategory"), Type.PinValueType.TerminalSubCategory.ToString());
            if (Type.PinValueType.TerminalSubCategoryObject.IsValid())
            {
                Val->SetStringField(TEXT("subCategoryObject"), Type.PinValueType.TerminalSubCategoryObject->GetPathName());
            }
            Obj->SetObjectField(TEXT("valueType"), Val);
        }
        return Obj;
    }

    FJsonObj EncodePin(UEdGraphPin* Pin)
    {
        FJsonObj Obj = MakeShared<FJsonObject>();
        Obj->SetStringField(TEXT("id"), Pin->PinId.ToString(EGuidFormats::Digits));
        Obj->SetStringField(TEXT("name"), Pin->PinName.ToString());
        Obj->SetStringField(TEXT("direction"), Pin->Direction == EGPD_Input ? TEXT("input") : TEXT("output"));
        Obj->SetObjectField(TEXT("type"), EncodePinType(Pin->PinType));
        // Default value (only meaningful when no link)
        if (Pin->LinkedTo.Num() == 0)
        {
            if (Pin->DefaultObject)
            {
                Obj->SetStringField(TEXT("defaultValue"), Pin->DefaultObject->GetPathName());
            }
            else if (!Pin->DefaultTextValue.IsEmpty())
            {
                Obj->SetStringField(TEXT("defaultValue"), Pin->DefaultTextValue.ToString());
            }
            else
            {
                Obj->SetStringField(TEXT("defaultValue"), Pin->DefaultValue);
            }
        }
        else
        {
            Obj->SetField(TEXT("defaultValue"), MakeShared<FJsonValueNull>());
        }
        Obj->SetBoolField(TEXT("isHidden"), Pin->bHidden);
        Obj->SetBoolField(TEXT("isOrphaned"), Pin->bOrphanedPin);
        return Obj;
    }

    FString NodeIdString(UEdGraphNode* Node)
    {
        return Node->NodeGuid.ToString(EGuidFormats::Digits);
    }

    void EncodeNodeClassSpecific(UEdGraphNode* Node, FJsonObj& Out)
    {
        if (UK2Node_CallFunction* C = Cast<UK2Node_CallFunction>(Node))
        {
            FJsonObj Ref = MakeShared<FJsonObject>();
            UClass* Parent = C->FunctionReference.GetMemberParentClass(C->GetBlueprintClassFromNode());
            Ref->SetStringField(TEXT("memberParent"), PathOrEmpty(Parent));
            Ref->SetStringField(TEXT("memberName"), C->FunctionReference.GetMemberName().ToString());
            Ref->SetBoolField(TEXT("isSelfContext"), C->FunctionReference.IsSelfContext());
            Out->SetObjectField(TEXT("functionRef"), Ref);
        }
        else if (UK2Node_Variable* V = Cast<UK2Node_Variable>(Node))
        {
            FJsonObj Ref = MakeShared<FJsonObject>();
            UClass* Parent = V->VariableReference.GetMemberParentClass(V->GetBlueprintClassFromNode());
            Ref->SetStringField(TEXT("ownerClass"), PathOrEmpty(Parent));
            Ref->SetStringField(TEXT("varName"), V->VariableReference.GetMemberName().ToString());
            Ref->SetBoolField(TEXT("isSelfContext"), V->VariableReference.IsSelfContext());
            Ref->SetStringField(TEXT("op"), Cast<UK2Node_VariableSet>(Node) ? TEXT("set") : TEXT("get"));
            Out->SetObjectField(TEXT("variableRef"), Ref);
        }
        else if (UK2Node_CustomEvent* CE = Cast<UK2Node_CustomEvent>(Node))
        {
            Out->SetStringField(TEXT("customEventName"), CE->CustomFunctionName.ToString());
        }
        else if (UK2Node_MacroInstance* M = Cast<UK2Node_MacroInstance>(Node))
        {
            FJsonObj Ref = MakeShared<FJsonObject>();
            if (UEdGraph* MG = M->GetMacroGraph())
            {
                Ref->SetStringField(TEXT("graphPath"), MG->GetPathName());
                Ref->SetStringField(TEXT("graphName"), MG->GetName());
            }
            Out->SetObjectField(TEXT("macroRef"), Ref);
        }
        else if (UK2Node_DynamicCast* Cst = Cast<UK2Node_DynamicCast>(Node))
        {
            Out->SetStringField(TEXT("castTo"), PathOrEmpty(Cst->TargetType));
        }
        else if (UK2Node_Event* E = Cast<UK2Node_Event>(Node))
        {
            FJsonObj Ref = MakeShared<FJsonObject>();
            Ref->SetStringField(TEXT("eventName"), E->EventReference.GetMemberName().ToString());
            UClass* Parent = E->EventReference.GetMemberParentClass(E->GetBlueprintClassFromNode());
            Ref->SetStringField(TEXT("memberParent"), PathOrEmpty(Parent));
            Out->SetObjectField(TEXT("eventRef"), Ref);
        }
    }

    bool IsCommentNode(UEdGraphNode* Node)
    {
        return Cast<UEdGraphNode_Comment>(Node) != nullptr;
    }

    // Returns the comment-region id (or empty) whose bounds contain the given node.
    FString FindCommentRegionFor(UEdGraphNode* Node, const TArray<UEdGraphNode_Comment*>& Comments)
    {
        const int32 NX = Node->NodePosX;
        const int32 NY = Node->NodePosY;
        for (UEdGraphNode_Comment* C : Comments)
        {
            const int32 CX = C->NodePosX;
            const int32 CY = C->NodePosY;
            const int32 CW = C->NodeWidth;
            const int32 CH = C->NodeHeight;
            if (NX >= CX && NX <= CX + CW && NY >= CY && NY <= CY + CH)
            {
                return C->NodeGuid.ToString(EGuidFormats::Digits);
            }
        }
        return FString();
    }

    void CollectExternalRefsFromPin(UEdGraphPin* Pin, TSet<FString>& OutRefs)
    {
        if (Pin->PinType.PinSubCategoryObject.IsValid())
        {
            const FString Path = Pin->PinType.PinSubCategoryObject->GetPathName();
            if (Path.StartsWith(TEXT("/Game/")) || Path.StartsWith(TEXT("/Script/")))
            {
                OutRefs.Add(Path);
            }
        }
        if (Pin->DefaultObject)
        {
            OutRefs.Add(Pin->DefaultObject->GetPathName());
        }
    }

    FString EncodeGraphKind(UEdGraph* Graph, UBlueprint* BP)
    {
        if (BP->UbergraphPages.Contains(Graph)) return TEXT("EventGraph");
        if (BP->FunctionGraphs.Contains(Graph))
        {
            if (Graph->GetName() == TEXT("UserConstructionScript")) return TEXT("ConstructionScript");
            return TEXT("Function");
        }
        if (BP->MacroGraphs.Contains(Graph)) return TEXT("Macro");
        if (UAnimBlueprint* ABP = Cast<UAnimBlueprint>(BP))
        {
            // Anim graphs live in FunctionGraphs but are conceptually different
            if (Graph->GetName() == TEXT("AnimGraph")) return TEXT("AnimGraph");
        }
        return TEXT("Function");
    }

    FJsonObj EncodeGraph(UEdGraph* Graph, UBlueprint* BP, TSet<FString>& OutExternalRefs)
    {
        FJsonObj Out = MakeShared<FJsonObject>();
        Out->SetStringField(TEXT("id"), FString::Printf(TEXT("graph_%s"), *Graph->GetName()));
        Out->SetStringField(TEXT("kind"), EncodeGraphKind(Graph, BP));
        Out->SetStringField(TEXT("name"), Graph->GetName());

        // Function-graph signature (entry node) + locals
        TArray<FJsonVal> Locals;
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(Node))
            {
                for (const FBPVariableDescription& LV : Entry->LocalVariables)
                {
                    FJsonObj LJ = MakeShared<FJsonObject>();
                    LJ->SetStringField(TEXT("name"), LV.VarName.ToString());
                    LJ->SetObjectField(TEXT("type"), EncodePinType(LV.VarType));
                    LJ->SetStringField(TEXT("default"), LV.DefaultValue);
                    Locals.Add(MakeShared<FJsonValueObject>(LJ));
                }
                break;
            }
        }
        Out->SetArrayField(TEXT("localVariables"), Locals);

        // Comments
        TArray<UEdGraphNode_Comment*> Comments;
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (UEdGraphNode_Comment* C = Cast<UEdGraphNode_Comment>(Node))
            {
                Comments.Add(C);
            }
        }
        TArray<FJsonVal> CommentArr;
        for (UEdGraphNode_Comment* C : Comments)
        {
            FJsonObj CJ = MakeShared<FJsonObject>();
            CJ->SetStringField(TEXT("id"), C->NodeGuid.ToString(EGuidFormats::Digits));
            CJ->SetStringField(TEXT("title"), C->NodeComment);
            TArray<FJsonVal> Bounds = {
                MakeShared<FJsonValueNumber>(C->NodePosX),
                MakeShared<FJsonValueNumber>(C->NodePosY),
                MakeShared<FJsonValueNumber>(C->NodeWidth),
                MakeShared<FJsonValueNumber>(C->NodeHeight)
            };
            CJ->SetArrayField(TEXT("bounds"), Bounds);
            TArray<FJsonVal> Color = {
                MakeShared<FJsonValueNumber>(C->CommentColor.R),
                MakeShared<FJsonValueNumber>(C->CommentColor.G),
                MakeShared<FJsonValueNumber>(C->CommentColor.B),
                MakeShared<FJsonValueNumber>(C->CommentColor.A)
            };
            CJ->SetArrayField(TEXT("color"), Color);
            CommentArr.Add(MakeShared<FJsonValueObject>(CJ));
        }
        Out->SetArrayField(TEXT("comments"), CommentArr);

        // Nodes + Links
        TArray<FJsonVal> NodeArr;
        TArray<FJsonVal> LinkArr;

        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (IsCommentNode(Node)) continue; // Comments handled separately

            FJsonObj NJ = MakeShared<FJsonObject>();
            NJ->SetStringField(TEXT("id"), NodeIdString(Node));
            NJ->SetStringField(TEXT("class"), Node->GetClass()->GetName());
            NJ->SetStringField(TEXT("title"), Node->GetNodeTitle(ENodeTitleType::ListView).ToString());
            NJ->SetStringField(TEXT("subtitle"), Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString());

            TArray<FJsonVal> Pos = {
                MakeShared<FJsonValueNumber>(Node->NodePosX),
                MakeShared<FJsonValueNumber>(Node->NodePosY)
            };
            NJ->SetArrayField(TEXT("position"), Pos);

            const FString Region = FindCommentRegionFor(Node, Comments);
            if (!Region.IsEmpty()) NJ->SetStringField(TEXT("commentBox"), Region);
            else NJ->SetField(TEXT("commentBox"), MakeShared<FJsonValueNull>());

            NJ->SetStringField(TEXT("nodeComment"), Node->NodeComment);
            NJ->SetBoolField(TEXT("breakpoint"), false);

            if (UK2Node* K2 = Cast<UK2Node>(Node))
            {
                NJ->SetBoolField(TEXT("isPure"), K2->IsNodePure());
                NJ->SetBoolField(TEXT("isLatent"), K2->IsNodeSafeToIgnore() ? false :
                    (K2->GetClass()->HasMetaData(TEXT("Latent"))));
            }
            NJ->SetBoolField(TEXT("advanced"), Node->AdvancedPinDisplay == ENodeAdvancedPins::Hidden);

            EncodeNodeClassSpecific(Node, NJ);

            // Pins
            TArray<FJsonVal> Pins;
            for (UEdGraphPin* Pin : Node->Pins)
            {
                Pins.Add(MakeShared<FJsonValueObject>(EncodePin(Pin)));
                CollectExternalRefsFromPin(Pin, OutExternalRefs);

                // Emit links (output side only — avoids duplicates)
                if (Pin->Direction == EGPD_Output)
                {
                    for (UEdGraphPin* Linked : Pin->LinkedTo)
                    {
                        if (!Linked || !Linked->GetOwningNode()) continue;
                        FJsonObj L = MakeShared<FJsonObject>();
                        FJsonObj From = MakeShared<FJsonObject>();
                        From->SetStringField(TEXT("node"), NodeIdString(Node));
                        From->SetStringField(TEXT("pin"), Pin->PinId.ToString(EGuidFormats::Digits));
                        FJsonObj To = MakeShared<FJsonObject>();
                        To->SetStringField(TEXT("node"), NodeIdString(Linked->GetOwningNode()));
                        To->SetStringField(TEXT("pin"), Linked->PinId.ToString(EGuidFormats::Digits));
                        L->SetObjectField(TEXT("from"), From);
                        L->SetObjectField(TEXT("to"), To);
                        LinkArr.Add(MakeShared<FJsonValueObject>(L));
                    }
                }
            }
            NJ->SetArrayField(TEXT("pins"), Pins);

            NodeArr.Add(MakeShared<FJsonValueObject>(NJ));
        }

        Out->SetArrayField(TEXT("nodes"), NodeArr);
        Out->SetArrayField(TEXT("links"), LinkArr);
        return Out;
    }

    FString BlueprintTypeString(EBlueprintType T)
    {
        switch (T)
        {
            case BPTYPE_Normal:           return TEXT("Normal");
            case BPTYPE_Const:            return TEXT("Const");
            case BPTYPE_MacroLibrary:     return TEXT("MacroLibrary");
            case BPTYPE_Interface:        return TEXT("Interface");
            case BPTYPE_LevelScript:      return TEXT("LevelScript");
            case BPTYPE_FunctionLibrary:  return TEXT("FunctionLibrary");
            default:                      return TEXT("Unknown");
        }
    }
}

FString UBlueprintIntrospectionBFL::DumpBlueprintJSON(UBlueprint* Blueprint)
{
    if (!Blueprint) return FString();

    FJsonObj Root = MakeShared<FJsonObject>();
    TSet<FString> ExternalRefs;

    // -------- blueprint --------
    {
        FJsonObj BP = MakeShared<FJsonObject>();
        BP->SetStringField(TEXT("path"), Blueprint->GetPathName());
        BP->SetStringField(TEXT("name"), Blueprint->GetName());

        const FString TypeStr = (Cast<UAnimBlueprint>(Blueprint) != nullptr)
            ? TEXT("Anim") : BlueprintTypeString(Blueprint->BlueprintType);
        BP->SetStringField(TEXT("blueprintType"), TypeStr);

        BP->SetStringField(TEXT("parentClass"), PathOrEmpty(Blueprint->ParentClass));

        TArray<FJsonVal> Chain;
        for (UClass* C = Blueprint->ParentClass; C; C = C->GetSuperClass())
        {
            Chain.Add(MakeShared<FJsonValueString>(C->GetName()));
        }
        BP->SetArrayField(TEXT("parentChain"), Chain);

        TArray<FJsonVal> Ifaces;
        for (const FBPInterfaceDescription& I : Blueprint->ImplementedInterfaces)
        {
            if (I.Interface) Ifaces.Add(MakeShared<FJsonValueString>(I.Interface->GetPathName()));
        }
        BP->SetArrayField(TEXT("interfaces"), Ifaces);

        FJsonObj Flags = MakeShared<FJsonObject>();
        Flags->SetBoolField(TEXT("abstract"), Blueprint->bGenerateAbstractClass);
        Flags->SetBoolField(TEXT("const"),    Blueprint->bGenerateConstClass);
        Flags->SetBoolField(TEXT("deprecated"), Blueprint->bDeprecate);
        BP->SetObjectField(TEXT("flags"), Flags);

        BP->SetBoolField(TEXT("compiles"), Blueprint->Status == BS_UpToDate || Blueprint->Status == BS_UpToDateWithWarnings);

        Root->SetObjectField(TEXT("blueprint"), BP);
    }

    // -------- variables --------
    {
        TArray<FJsonVal> Arr;
        for (const FBPVariableDescription& V : Blueprint->NewVariables)
        {
            FJsonObj VJ = MakeShared<FJsonObject>();
            VJ->SetStringField(TEXT("name"), V.VarName.ToString());
            VJ->SetObjectField(TEXT("type"), EncodePinType(V.VarType));
            VJ->SetStringField(TEXT("default"), V.DefaultValue);
            VJ->SetStringField(TEXT("category"), V.Category.ToString());
            FString Tooltip;
            FBlueprintEditorUtils::GetBlueprintVariableMetaData(Blueprint, V.VarName, nullptr, FName(TEXT("tooltip")), Tooltip);
            VJ->SetStringField(TEXT("tooltip"), Tooltip);

            const TCHAR* Rep = TEXT("None");
            if (V.PropertyFlags & CPF_RepNotify) Rep = TEXT("RepNotify");
            else if (V.PropertyFlags & CPF_Net)   Rep = TEXT("Replicated");
            VJ->SetStringField(TEXT("replication"), Rep);
            VJ->SetStringField(TEXT("repNotify"), V.RepNotifyFunc.ToString());

            TArray<FJsonVal> Flags;
            if (V.PropertyFlags & CPF_Edit) Flags.Add(MakeShared<FJsonValueString>(TEXT("EditAnywhere")));
            if (V.PropertyFlags & CPF_BlueprintVisible) Flags.Add(MakeShared<FJsonValueString>(TEXT("BlueprintReadable")));
            if ((V.PropertyFlags & CPF_BlueprintReadOnly) == 0 && (V.PropertyFlags & CPF_BlueprintVisible))
                Flags.Add(MakeShared<FJsonValueString>(TEXT("BlueprintReadWrite")));
            if (V.PropertyFlags & CPF_DisableEditOnInstance) Flags.Add(MakeShared<FJsonValueString>(TEXT("EditDefaultsOnly")));
            if (V.PropertyFlags & CPF_DisableEditOnTemplate) Flags.Add(MakeShared<FJsonValueString>(TEXT("EditInstanceOnly")));
            VJ->SetArrayField(TEXT("flags"), Flags);
            VJ->SetBoolField(TEXT("inherited"), false);

            Arr.Add(MakeShared<FJsonValueObject>(VJ));
        }
        Root->SetArrayField(TEXT("variables"), Arr);
    }

    // -------- components (SCS) --------
    {
        TArray<FJsonVal> Arr;
        if (Blueprint->SimpleConstructionScript)
        {
            for (USCS_Node* N : Blueprint->SimpleConstructionScript->GetAllNodes())
            {
                if (!N || !N->ComponentTemplate) continue;
                FJsonObj CJ = MakeShared<FJsonObject>();
                CJ->SetStringField(TEXT("name"), N->GetVariableName().ToString());
                CJ->SetStringField(TEXT("class"), N->ComponentTemplate->GetClass()->GetPathName());

                FString Parent;
                if (N->ParentComponentOrVariableName != NAME_None) Parent = N->ParentComponentOrVariableName.ToString();
                else
                {
                    for (USCS_Node* P : Blueprint->SimpleConstructionScript->GetAllNodes())
                        if (P && P->ChildNodes.Contains(N)) { Parent = P->GetVariableName().ToString(); break; }
                }
                CJ->SetStringField(TEXT("attachParent"), Parent);
                CJ->SetStringField(TEXT("attachSocket"), N->AttachToName.ToString());

                if (USceneComponent* SC = Cast<USceneComponent>(N->ComponentTemplate))
                {
                    FJsonObj X = MakeShared<FJsonObject>();
                    const FVector L = SC->GetRelativeLocation();
                    const FRotator R = SC->GetRelativeRotation();
                    const FVector S = SC->GetRelativeScale3D();
                    TArray<FJsonVal> LV = { MakeShared<FJsonValueNumber>(L.X), MakeShared<FJsonValueNumber>(L.Y), MakeShared<FJsonValueNumber>(L.Z) };
                    TArray<FJsonVal> RV = { MakeShared<FJsonValueNumber>(R.Pitch), MakeShared<FJsonValueNumber>(R.Yaw), MakeShared<FJsonValueNumber>(R.Roll) };
                    TArray<FJsonVal> SV = { MakeShared<FJsonValueNumber>(S.X), MakeShared<FJsonValueNumber>(S.Y), MakeShared<FJsonValueNumber>(S.Z) };
                    X->SetArrayField(TEXT("loc"), LV);
                    X->SetArrayField(TEXT("rot"), RV);
                    X->SetArrayField(TEXT("scale"), SV);
                    CJ->SetObjectField(TEXT("relativeTransform"), X);
                }

                FJsonObj Over = MakeShared<FJsonObject>();
                if (USkeletalMeshComponent* SK = Cast<USkeletalMeshComponent>(N->ComponentTemplate))
                {
                    if (SK->GetSkeletalMeshAsset()) Over->SetStringField(TEXT("SkeletalMesh"), SK->GetSkeletalMeshAsset()->GetPathName());
                    if (SK->AnimClass) Over->SetStringField(TEXT("AnimClass"), SK->AnimClass->GetPathName());
                }
                CJ->SetObjectField(TEXT("overriddenDefaults"), Over);
                CJ->SetBoolField(TEXT("inherited"), false);

                Arr.Add(MakeShared<FJsonValueObject>(CJ));
            }
        }
        Root->SetArrayField(TEXT("components"), Arr);
    }

    // -------- graphs (event + function + macro) --------
    {
        TArray<FJsonVal> Arr;
        TArray<UEdGraph*> AllGraphs;
        AllGraphs.Append(Blueprint->UbergraphPages);
        AllGraphs.Append(Blueprint->FunctionGraphs);
        AllGraphs.Append(Blueprint->MacroGraphs);
        for (UEdGraph* G : AllGraphs)
        {
            if (!G) continue;
            Arr.Add(MakeShared<FJsonValueObject>(EncodeGraph(G, Blueprint, ExternalRefs)));
        }
        Root->SetArrayField(TEXT("graphs"), Arr);
    }

    // -------- functions --------
    {
        TArray<FJsonVal> Arr;
        for (UEdGraph* G : Blueprint->FunctionGraphs)
        {
            if (!G) continue;
            FJsonObj F = MakeShared<FJsonObject>();
            F->SetStringField(TEXT("graphId"), FString::Printf(TEXT("graph_%s"), *G->GetName()));
            F->SetStringField(TEXT("name"), G->GetName());

            // Find entry node
            UK2Node_FunctionEntry* Entry = nullptr;
            for (UEdGraphNode* N : G->Nodes)
            {
                Entry = Cast<UK2Node_FunctionEntry>(N);
                if (Entry) break;
            }
            if (Entry)
            {
                F->SetBoolField(TEXT("isPure"), (Entry->GetFunctionFlags() & FUNC_BlueprintPure) != 0);

                FString AccessSpec = TEXT("Public");
                if (Entry->GetFunctionFlags() & FUNC_Protected) AccessSpec = TEXT("Protected");
                else if (Entry->GetFunctionFlags() & FUNC_Private) AccessSpec = TEXT("Private");
                F->SetStringField(TEXT("accessSpecifier"), AccessSpec);

                F->SetStringField(TEXT("category"), Entry->MetaData.Category.ToString());
                F->SetStringField(TEXT("tooltip"), Entry->MetaData.ToolTip.ToString());

                TArray<FJsonVal> Inputs, Outputs;
                for (UEdGraphPin* P : Entry->Pins)
                {
                    if (P->PinName == UEdGraphSchema_K2::PN_Then || P->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                    if (P->Direction != EGPD_Output) continue; // Entry's outputs == function inputs
                    FJsonObj IJ = MakeShared<FJsonObject>();
                    IJ->SetStringField(TEXT("name"), P->PinName.ToString());
                    IJ->SetObjectField(TEXT("type"), EncodePinType(P->PinType));
                    IJ->SetStringField(TEXT("default"), P->DefaultValue);
                    Inputs.Add(MakeShared<FJsonValueObject>(IJ));
                }
                // Function results pin (outputs) lives on UK2Node_FunctionResult
                for (UEdGraphNode* N : G->Nodes)
                {
                    if (UK2Node_FunctionResult* R = Cast<UK2Node_FunctionResult>(N))
                    {
                        for (UEdGraphPin* P : R->Pins)
                        {
                            if (P->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                            if (P->Direction != EGPD_Input) continue; // Result's inputs == function outputs
                            FJsonObj OJ = MakeShared<FJsonObject>();
                            OJ->SetStringField(TEXT("name"), P->PinName.ToString());
                            OJ->SetObjectField(TEXT("type"), EncodePinType(P->PinType));
                            Outputs.Add(MakeShared<FJsonValueObject>(OJ));
                        }
                    }
                }
                F->SetArrayField(TEXT("inputs"), Inputs);
                F->SetArrayField(TEXT("outputs"), Outputs);
            }
            F->SetBoolField(TEXT("isOverride"), false);
            Arr.Add(MakeShared<FJsonValueObject>(F));
        }
        Root->SetArrayField(TEXT("functions"), Arr);
    }

    // -------- macros --------
    {
        TArray<FJsonVal> Arr;
        for (UEdGraph* G : Blueprint->MacroGraphs)
        {
            if (!G) continue;
            FJsonObj M = MakeShared<FJsonObject>();
            M->SetStringField(TEXT("graphId"), FString::Printf(TEXT("graph_%s"), *G->GetName()));
            M->SetStringField(TEXT("name"), G->GetName());
            Arr.Add(MakeShared<FJsonValueObject>(M));
        }
        Root->SetArrayField(TEXT("macros"), Arr);
    }

    // -------- interfaces.implemented --------
    {
        FJsonObj IObj = MakeShared<FJsonObject>();
        TArray<FJsonVal> Arr;
        for (const FBPInterfaceDescription& I : Blueprint->ImplementedInterfaces)
        {
            FJsonObj IJ = MakeShared<FJsonObject>();
            IJ->SetStringField(TEXT("interfacePath"), PathOrEmpty(I.Interface));
            TArray<FJsonVal> Events;
            for (UEdGraph* EG : I.Graphs)
            {
                if (EG) Events.Add(MakeShared<FJsonValueString>(EG->GetName()));
            }
            IJ->SetArrayField(TEXT("events"), Events);
            Arr.Add(MakeShared<FJsonValueObject>(IJ));
        }
        IObj->SetArrayField(TEXT("implemented"), Arr);
        Root->SetObjectField(TEXT("interfaces"), IObj);
    }

    // -------- delegates --------
    {
        TArray<FJsonVal> Arr;
        for (UEdGraph* G : Blueprint->DelegateSignatureGraphs)
        {
            if (!G) continue;
            FJsonObj D = MakeShared<FJsonObject>();
            D->SetStringField(TEXT("name"), G->GetName());
            D->SetStringField(TEXT("kind"), TEXT("Multicast"));
            // Signature is on the delegate signature node within the graph
            TArray<FJsonVal> Sig;
            for (UEdGraphNode* N : G->Nodes)
            {
                if (UK2Node_FunctionEntry* Entry = Cast<UK2Node_FunctionEntry>(N))
                {
                    for (UEdGraphPin* P : Entry->Pins)
                    {
                        if (P->Direction != EGPD_Output) continue;
                        if (P->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec) continue;
                        FJsonObj PJ = MakeShared<FJsonObject>();
                        PJ->SetStringField(TEXT("name"), P->PinName.ToString());
                        PJ->SetObjectField(TEXT("type"), EncodePinType(P->PinType));
                        Sig.Add(MakeShared<FJsonValueObject>(PJ));
                    }
                }
            }
            D->SetArrayField(TEXT("signature"), Sig);
            Arr.Add(MakeShared<FJsonValueObject>(D));
        }
        Root->SetArrayField(TEXT("delegates"), Arr);
    }

    // -------- timelines --------
    {
        TArray<FJsonVal> Arr;
        for (UTimelineTemplate* T : Blueprint->Timelines)
        {
            if (!T) continue;
            FJsonObj TJ = MakeShared<FJsonObject>();
            TJ->SetStringField(TEXT("name"), T->GetVariableName().ToString());
            TJ->SetNumberField(TEXT("length"), T->TimelineLength);
            TJ->SetBoolField(TEXT("loop"), T->bLoop);
            TArray<FJsonVal> Tracks;
            for (const FTTFloatTrack& FT : T->FloatTracks)
            {
                FJsonObj TK = MakeShared<FJsonObject>();
                TK->SetStringField(TEXT("name"), FT.GetTrackName().ToString());
                TK->SetStringField(TEXT("kind"), TEXT("Float"));
                TArray<FJsonVal> Keys;
                if (FT.CurveFloat)
                {
                    for (auto It = FT.CurveFloat->FloatCurve.GetKeyIterator(); It; ++It)
                    {
                        TArray<FJsonVal> KV = { MakeShared<FJsonValueNumber>(It->Time), MakeShared<FJsonValueNumber>(It->Value) };
                        Keys.Add(MakeShared<FJsonValueArray>(KV));
                    }
                }
                TK->SetArrayField(TEXT("keys"), Keys);
                Tracks.Add(MakeShared<FJsonValueObject>(TK));
            }
            TJ->SetArrayField(TEXT("tracks"), Tracks);
            Arr.Add(MakeShared<FJsonValueObject>(TJ));
        }
        Root->SetArrayField(TEXT("timelines"), Arr);
    }

    // -------- animBlueprint --------
    if (UAnimBlueprint* ABP = Cast<UAnimBlueprint>(Blueprint))
    {
        FJsonObj A = MakeShared<FJsonObject>();
        A->SetStringField(TEXT("targetSkeleton"), PathOrEmpty(ABP->TargetSkeleton));
        TArray<FJsonVal> SMs;
        for (UEdGraph* G : Blueprint->FunctionGraphs)
        {
            if (G && G->GetName().Contains(TEXT("StateMachine")))
            {
                SMs.Add(MakeShared<FJsonValueString>(G->GetName()));
            }
        }
        A->SetArrayField(TEXT("stateMachineGraphs"), SMs);
        Root->SetObjectField(TEXT("animBlueprint"), A);
    }
    else
    {
        Root->SetField(TEXT("animBlueprint"), MakeShared<FJsonValueNull>());
    }

    // -------- externalReferences --------
    {
        TArray<FJsonVal> Arr;
        TArray<FString> Sorted = ExternalRefs.Array();
        Sorted.Sort();
        for (const FString& S : Sorted) Arr.Add(MakeShared<FJsonValueString>(S));
        Root->SetArrayField(TEXT("externalReferences"), Arr);
    }

    // Serialize
    FString Out;
    TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
    FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);
    return Out;
}

FString UBlueprintIntrospectionBFL::DumpBlueprintJSONByPath(const FString& BlueprintPath, const FString& OutDir)
{
    UObject* Loaded = StaticLoadObject(UBlueprint::StaticClass(), nullptr, *BlueprintPath);
    UBlueprint* BP = Cast<UBlueprint>(Loaded);
    if (!BP)
    {
        UE_LOG(LogTemp, Warning, TEXT("DumpBlueprintJSONByPath: failed to load '%s'"), *BlueprintPath);
        return FString();
    }
    const FString Json = DumpBlueprintJSON(BP);
    if (Json.IsEmpty()) return FString();

    FString SafeName = BP->GetName();
    SafeName.ReplaceInline(TEXT("/"), TEXT("_"));
    SafeName.ReplaceInline(TEXT(":"), TEXT("_"));
    SafeName.ReplaceInline(TEXT("."), TEXT("_"));

    const FString Dir = OutDir.IsEmpty() ? FPaths::ProjectSavedDir() / TEXT("BlueprintDumps") : OutDir;
    IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
    const FString FullPath = Dir / (SafeName + TEXT(".json"));

    FFileHelper::SaveStringToFile(Json, *FullPath, FFileHelper::EEncodingOptions::ForceUTF8);
    UE_LOG(LogTemp, Log, TEXT("DumpBlueprintJSONByPath: wrote %s (%d bytes)"), *FullPath, Json.Len());
    return FullPath;
}
