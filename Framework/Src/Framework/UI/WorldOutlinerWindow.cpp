// "World Outliner" window (View > World Outliner), including the 3D viewport
// node picking and the per-leaf-type inspector sections. It also owns the node
// selection: BuildSelectionInput() runs every frame from FrameworkUI, whether
// the window is open or not.

#include "Framework/FrameworkPCH.h"
#include "Framework/UI/WorldOutlinerWindow.h"
#include "Framework/UI/FrameworkUI.h"
#include "Framework/UI/FrameworkUIWidgets.h"
#include "Gfx/Scene.h"
#include "Gfx/SceneGraph.h"
#include "Gfx/MeshInstance.h"
#include "Gfx/SceneHeightmap.h"
#include "Gfx/Mesh.h"
#include "Gfx/Material.h"
#include "Gfx/SceneLights.h"
#include "Gfx/SceneCamera.h"
#include "Gfx/RenderView.h"
#include "Gfx/Camera.h"
#include "Gfx/RenderStages/ObjectOutlineRenderStage.h"
#include "Gfx/RenderStages/DebugRenderStage.h"
#include "ImGuizmo/ImGuizmo.h"
#include <SDL3/SDL.h>
#include <imgui/imgui_internal.h>   // ImGui::IsMouseDragPastThreshold (BuildViewportPicking)

namespace
{
    using alm::fw::TextRightAligned;

    constexpr uint32_t kAllLeafTypesMask = (1u << (size_t)alm::gfx::SceneGraphLeaf::Type::_Size) - 1;
    constexpr size_t kLeafTypeFilterColumns = 3;
    constexpr size_t kLeafTypeFilterRows = ((size_t)alm::gfx::SceneGraphLeaf::Type::_Size + kLeafTypeFilterColumns - 1) / kLeafTypeFilterColumns;

    const char* SceneGraphLeafTypeToString(alm::gfx::SceneGraphLeaf::Type type)
    {
        using Type = alm::gfx::SceneGraphLeaf::Type;
        switch (type)
        {
        case Type::MeshInstance:		return "MeshInstance";
        case Type::Camera:				return "Camera";
        case Type::DirectionalLight:	return "DirectionalLight";
        case Type::PointLight:			return "PointLight";
        case Type::SpotLight:			return "SpotLight";
        case Type::Heightmap:			return "Heightmap";
        default:						assert(0); return "Unknown";
        }
    }

    // Per-leaf-type checkboxes (mirrors ResourcesWindow::BuildTypeFilter).
    void BuildLeafTypeFilter(uint32_t& visibleTypeMask)
    {
        // Tri-state "All": checked = all visible, unchecked = none, mixed = partial.
        const bool allOn = (visibleTypeMask & kAllLeafTypesMask) == kAllLeafTypesMask;
        const bool allOff = visibleTypeMask == 0;
        ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, !allOn && !allOff);
        bool allValue = allOn;
        if (ImGui::Checkbox("All", &allValue))
            visibleTypeMask = allOn ? 0u : kAllLeafTypesMask;
        ImGui::PopItemFlag();

        if (ImGui::BeginTable("##leaf_type_filter", (int)kLeafTypeFilterColumns))
        {
            for (size_t row = 0; row < kLeafTypeFilterRows; ++row)
            {
                ImGui::TableNextRow();
                for (size_t col = 0; col < kLeafTypeFilterColumns; ++col)
                {
                    const size_t typeIdx = row + col * kLeafTypeFilterRows;
                    ImGui::TableNextColumn();
                    if (typeIdx >= (size_t)alm::gfx::SceneGraphLeaf::Type::_Size)
                        continue;

                    const auto type = (alm::gfx::SceneGraphLeaf::Type)typeIdx;
                    const uint32_t bit = 1u << typeIdx;

                    bool visible = visibleTypeMask & bit;
                    if (ImGui::Checkbox(SceneGraphLeafTypeToString(type), &visible))
                        visibleTypeMask = visible ? (visibleTypeMask | bit) : (visibleTypeMask & ~bit);

                    // Right click: show only this type.
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
                        visibleTypeMask = bit;
                }
            }
            ImGui::EndTable();
        }
    }

    void PropertyRowText(const char* label, const char* value, std::function<void()> onClick = nullptr)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value (fake input)
        ImGui::TableNextColumn();
        ImGui::PushID(value);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
        if (onClick)
        {
            // A button clearly reads as clickable (a disabled InputText suggests the text is editable).
            // ImGui centers button labels, so the text is drawn manually on top, left-aligned.
            const ImVec2 buttonPos = ImGui::GetCursorScreenPos();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::Button("##value", ImVec2(-FLT_MIN, 0.f)))
                onClick();
            ImGui::SameLine();
            ImGui::SetCursorScreenPos(ImVec2(buttonPos.x + ImGui::GetStyle().FramePadding.x, buttonPos.y));
            ImGui::TextUnformatted(value);
        }
        else
        {
            ImGui::BeginDisabled();
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputText("##value", (char*)value, strlen(value) + 1, ImGuiInputTextFlags_ReadOnly);
            ImGui::EndDisabled();
        }
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    void PropertyRowInt(const char* label, int value)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        ImGui::BeginDisabled();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputInt("##value", &value, 0, 0, ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    bool PropertyRowBool(const char* label, bool& value)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        bool mod = ImGui::Checkbox("##value", &value);
        ImGui::PopID();
        return mod;
    }

    void PropertyRowFloatConst(const char* label, float value)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        ImGui::BeginDisabled();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputFloat("##value", &value, 0.f, 0.f, "%.2f", ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    bool PropertyRowFloat(const char* label, float& value)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool mod = ImGui::InputFloat("##value", &value, 0.f, 0.f, "%.2f");
        ImGui::PopID();
        return mod;
    }

    void PropertyRowFloat3Const(const char* label, const float3& value)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        ImGui::BeginDisabled();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputFloat3("##value", (float*)&value.x, "%.2f", ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        ImGui::PopID();
    }

    bool PropertyRowFloat3(const char* label, float3& value)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool mod = ImGui::InputFloat3("##value", (float*)&value.x, "%.2f");
        ImGui::PopID();
        return mod;
    }

    bool PropertyRowColor(const char* label, float3& color)
    {
        ImGui::TableNextRow();
        // Label
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        TextRightAligned(label);
        // Value
        ImGui::TableNextColumn();
        ImGui::PushID(label);
        ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool mod = ImGui::ColorEdit3("", (float*)&color.x, ImGuiColorEditFlags_Float);
        ImGui::PopStyleVar();
        ImGui::PopID();
        return mod;
    }

    void BuildMeshInstanceLeaf(alm::fw::FrameworkUI* ui, const alm::gfx::MeshInstance* leaf)
    {
        const auto& mesh = leaf->GetMesh();

        if (ImGui::CollapsingHeader("Mesh", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::BeginTable("MatProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
            PropertyRowText("Name", mesh->GetName().c_str());
            ImGui::EndTable();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            const alm::rhi::PrimitiveTopology topo = mesh->GetPrimitiveTopology();

            ImGui::BeginTable("MeshProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 120.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

            switch (topo)
            {
            case alm::rhi::PrimitiveTopology::PointList:
                PropertyRowText("Primitive type", "PointList");
                break;
            case alm::rhi::PrimitiveTopology::TriangleList:
                PropertyRowText("Primitive type", "TriangleList");
                break;
            default:
                assert(0);
            }

            int primCount = alm::rhi::GetPrimitiveCount(mesh->GetIndexCount(), topo);
            PropertyRowInt("Primitive count", primCount);

            PropertyRowInt("Index count", mesh->GetIndexCount());

            int vertexCount = mesh->GetVertexBuffer()->GetDesc().sizeBytes / mesh->GetVertexFormat().VertexStride;
            PropertyRowInt("Vertex count", vertexCount);

            PropertyRowInt("IB size bytes", mesh->GetIndexBuffer()->GetDesc().sizeBytes);
            PropertyRowInt("VB size bytes", mesh->GetVertexBuffer()->GetDesc().sizeBytes);

            ImGui::EndTable();

            ImGui::SeparatorText("Vertex format");
            {
                const alm::gfx::Mesh::VertexFormat& vertexFormat = mesh->GetVertexFormat();

                ImGui::BeginTable("##flags", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
                ImGui::TableSetupColumn("cb0", ImGuiTableColumnFlags_WidthFixed, 0.0f);
                ImGui::TableSetupColumn("txt0", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                ImGui::TableSetupColumn("cb1", ImGuiTableColumnFlags_WidthFixed, 0.0f);
                ImGui::TableSetupColumn("txt1", ImGuiTableColumnFlags_WidthStretch, 1.0f);

                auto flagCell = [](const char* label, bool value)
                    {
                        ImGui::PushID((const void*)label);
                        ImGui::BeginDisabled();
                        ImGui::TableNextColumn();
                        ImGui::Checkbox("##cb", &value);
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(label);
                        ImGui::EndDisabled();
                        ImGui::PopID();
                    };

                // First row
                ImGui::TableNextRow();
                flagCell("Position", vertexFormat.PositionOffset != UINT32_MAX);
                flagCell("TexCoord0", vertexFormat.TexCoord0Offset != UINT32_MAX);

                // Second row
                ImGui::TableNextRow();
                flagCell("Normal", vertexFormat.NormalOffset != UINT32_MAX);
                flagCell("TexCoord1", vertexFormat.TexCoord1Offset != UINT32_MAX);

                // Third row
                ImGui::TableNextRow();
                flagCell("Tangent", vertexFormat.TangentOffset != UINT32_MAX);
                flagCell("Color", vertexFormat.ColorOffset != UINT32_MAX);

                ImGui::EndTable();
            }
        }

        if (ImGui::CollapsingHeader("Material", ImGuiTreeNodeFlags_DefaultOpen))
        {
            const auto& mat = mesh->GetMaterial();
            if (mat)
            {
                ImGui::BeginTable("MatProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
                ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 40.0f);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
                PropertyRowText("Name", mat->Name.c_str(), [ui, mat]() { ui->OpenMaterialPanel(mat); });
                ImGui::EndTable();
            }
        }
    }

    void BuildDirLightLeaf(alm::gfx::SceneDirectionalLight* light)
    {
        if (ImGui::CollapsingHeader("DirectionalLight", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::BeginTable("DirectionalLightProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
            PropertyRowText("Name", light->GetName().c_str());
            ImGui::EndTable();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::BeginTable("MeshProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 80.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

            bool enabled = light->IsEnabled();
            if (PropertyRowBool("Enabled", enabled))
                light->SetEnabled(enabled);

            bool shadowsEnabled = light->ShadowsEnabled();
            if (PropertyRowBool("Shadows Enabled", shadowsEnabled))
                light->SetShadowsEnabled(shadowsEnabled);

            float3 color = light->GetColor();
            if (PropertyRowColor("Color", color))
                light->SetColor(color);

            float3 dir = light->GetDirection();
            if (PropertyRowFloat3("Direction", dir))
                light->SetDirection(dir);

            float illuminance = light->GetIlluminance();
            if (PropertyRowFloat("Illuminance", illuminance))
                light->SetIlluminance(illuminance);

            float size = light->GetAngularSizeDeg();
            if (PropertyRowFloat("AngularSize", size))
                light->SetAngularSizeDeg(size);

            ImGui::EndTable();
        }
    }

    void BuildCameraLeaf(alm::gfx::SceneCamera* camera, alm::gfx::Camera* currentCamera)
    {
        auto* perspective = dynamic_cast<alm::gfx::PerspectiveCamera*>(camera);
        auto* orthographic = perspective ? nullptr : dynamic_cast<alm::gfx::OrthographicCamera*>(camera);
        assert(perspective || orthographic);

        if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::BeginTable("CameraProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

            if (auto node = camera->GetNode())
                PropertyRowText("Name", node->GetName().c_str());

            ImGui::EndTable();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::BeginTable("CameraProjectionProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 80.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

            if (perspective)
            {
                PropertyRowText("Projection", "Perspective");

                float zNear = perspective->GetNear();
                if (PropertyRowFloat("Near", zNear))
                    perspective->SetNear(zNear);

                if (perspective->HasFar())
                {
                    float zFar = perspective->GetFar();
                    if (PropertyRowFloat("Far", zFar))
                        perspective->SetFar(zFar);
                }
                else
                {
                    PropertyRowText("Far", "Infinite");
                }

                float vfov = perspective->GetVerticalFOVDeg();
                if (PropertyRowFloat("Vertical FOV", vfov))
                    perspective->SetVerticalFOV(glm::radians(vfov));

                if (perspective->HasAspect())
                {
                    float aspect = perspective->GetAspect();
                    if (PropertyRowFloat("Aspect", aspect))
                        perspective->SetAspect(aspect);
                }
                else
                {
                    PropertyRowText("Aspect", "Auto");
                }
            }
            else if (orthographic)
            {
                PropertyRowText("Projection", "Orthographic");

                float zNear = orthographic->GetNear();
                if (PropertyRowFloat("Near", zNear))
                    orthographic->SetNear(zNear);

                float zFar = orthographic->GetFar();
                if (PropertyRowFloat("Far", zFar))
                    orthographic->SetFar(zFar);

                float xMag = orthographic->GetXMag();
                if (PropertyRowFloat("X Magnification", xMag))
                    orthographic->SetXMag(xMag);

                float yMag = orthographic->GetYMag();
                if (PropertyRowFloat("Y Magnification", yMag))
                    orthographic->SetYMag(yMag);
            }

            ImGui::EndTable();

            if (ImGui::Button("Adopt"))
            {
                if (currentCamera)
                    alm::gfx::AdoptCamera(*currentCamera, *camera);
            }
        }
    }

    void BuildPointLightLeaf(alm::gfx::ScenePointLight* light)
    {
        if (ImGui::CollapsingHeader("PointLight", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::BeginTable("PointLightProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
            PropertyRowText("Name", light->GetName().c_str());
            ImGui::EndTable();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::BeginTable("MeshProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 80.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

            bool enabled = light->IsEnabled();
            if (PropertyRowBool("Enabled", enabled))
                light->SetEnabled(enabled);

            bool shadowsEnabled = light->ShadowsEnabled();
            if (PropertyRowBool("Shadows Enabled", shadowsEnabled))
                light->SetShadowsEnabled(shadowsEnabled);

            float3 color = light->GetColor();
            if (PropertyRowColor("Color", color))
                light->SetColor(color);

            float intensity = light->GetIntensity();
            if (PropertyRowFloat("Intensity", intensity))
                light->SetIntensity(intensity);

            float range = light->GetRange();
            if (PropertyRowFloat("Range", range))
                light->SetRange(range);

            float radius = light->GetRadius();
            if (PropertyRowFloat("Radius", radius))
                light->SetRadius(radius);

            ImGui::EndTable();
        }
    }

    void BuildSpotLightLeaf(alm::gfx::SceneSpotLight* light)
    {
        if (ImGui::CollapsingHeader("SpotLight", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::BeginTable("SpotLightProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 40.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
            PropertyRowText("Name", light->GetName().c_str());
            ImGui::EndTable();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::BeginTable("LightProps", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, 90.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

            bool enabled = light->IsEnabled();
            if (PropertyRowBool("Enabled", enabled))
                light->SetEnabled(enabled);

            bool shadowsEnabled = light->ShadowsEnabled();
            if (PropertyRowBool("Shadows Enabled", shadowsEnabled))
                light->SetShadowsEnabled(shadowsEnabled);

            float3 color = light->GetColor();
            if (PropertyRowColor("Color", color))
                light->SetColor(color);

            float3 dir = light->GetDirection();
            if (PropertyRowFloat3("Direction", dir))
                light->SetDirection(dir);

            float intensity = light->GetIntensity();
            if (PropertyRowFloat("Intensity", intensity))
                light->SetIntensity(intensity);

            float range = light->GetRange();
            if (PropertyRowFloat("Range", range))
                light->SetRange(range);

            float radius = light->GetRadius();
            if (PropertyRowFloat("Radius", radius))
                light->SetRadius(radius);

            float innerConeAngle = glm::degrees(light->GetInnerConeAngleRad());
            if (PropertyRowFloat("Inner Cone Angle", innerConeAngle))
                light->SetInnerConeAngleRad(glm::radians(innerConeAngle));

            float outerConeAngle = glm::degrees(light->GetOuterConeAngleRad());
            if (PropertyRowFloat("Outer Cone Angle", outerConeAngle))
                light->SetOuterConeAngleRad(glm::radians(outerConeAngle));

            ImGui::EndTable();
        }
    }

    void BuildHeightmapLeaf(const alm::gfx::SceneHeightmap*)
    {
        // TODO
    }
} // anonymous namespace

void alm::fw::WorldOutlinerWindow::SetSelectedNode(const alm::weak<alm::gfx::SceneGraphNode>& node)
{
    m_SelectedNode = node;

    auto outlineRS = m_UI.GetUIRenderView()->GetRenderGraph()->GetRenderStage<alm::gfx::ObjectOutlineRenderStage>();
    if (outlineRS)
    {
        if (m_SelectedNode && m_SelectedNode->GetLeaf() && m_SelectedNode->GetLeaf()->GetType() == gfx::SceneGraphLeaf::Type::MeshInstance)
        {
            auto meshInstance = alm::checked_pointer_cast<gfx::MeshInstance>(m_SelectedNode->GetLeaf());
            outlineRS->SetSelectedObject(meshInstance);
        }
        else
        {
            outlineRS->SetSelectedObject(nullptr);
        }
    }

    auto debugRS = m_UI.GetUIRenderView()->GetRenderGraph()->GetRenderStage<alm::gfx::DebugRenderStage>();
    if (debugRS)
        debugRS->SetSelectedNode(node);
}

void alm::fw::WorldOutlinerWindow::OpenWithSelectedNodeFocus()
{
    // Opens if closed (OnOpen focuses the selection), and re-focuses even if
    // the window was already open.
    SetOpen(true);
    FocusSelectedNode();
}

void alm::fw::WorldOutlinerWindow::FocusSelectedNode()
{
    if (!m_SelectedNode || m_SelectedNode.expired())
        return;

    m_ExpandAncestors.clear();
    for (auto parent = m_SelectedNode->GetParent(); parent; parent = parent->GetParent())
        m_ExpandAncestors.push_back(parent);
    m_ScrollToSelectedNode = true;
}

void alm::fw::WorldOutlinerWindow::BuildSelectionInput()
{
    if (m_SelectedNode && m_SelectedNode.expired())
        SetSelectedNode(nullptr);
    // ESC deselects the node, but not while the gizmo is being dragged: there ESC cancels the
    // drag itself (handled in BuildGizmo) and the selection is kept.
    // NOTE: IsUsingAny() must be used here: IsUsing() compares against ImGuizmo's own ID stack
    // and always returns false when queried outside the gizmo's PushID scope.
    if (m_SelectedNode && ImGui::IsKeyChordPressed(ImGuiKey_Escape) && !ImGuizmo::IsUsingAny())
        SetSelectedNode(nullptr);

    if (m_SelectedNode && ImGui::IsKeyChordPressed(ImGuiKey_Delete) && !ImGuizmo::IsUsingAny())
    {
        if (m_SelectedNode->GetParent())
        {
            m_SelectedNode->GetParent()->RemoveChild(m_SelectedNode);
            SetSelectedNode(nullptr);
        }
    }

    BuildViewportPicking();
}

void alm::fw::WorldOutlinerWindow::Build()
{
    if (!m_Open)
        return;

    ImGui::SetNextWindowSize(ImVec2(1300, 1000), ImGuiCond_Once);
    if (!BeginUIWindow())
        return;

    if (ImGui::BeginChild("##world_outliner_panel_left", ImVec2(450, 0), ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders))
    {
        // Left side
        m_Filter.Draw("Filter");
        ImGui::Spacing();
        BuildLeafTypeFilter(m_VisibleLeafTypeMask);
        ImGui::Separator();

        // Tree area: scrolls independently so the filters above stay visible.
        if (ImGui::BeginChild("##world_outliner_tree", ImVec2(0, 0), ImGuiChildFlags_None))
        {
            // Nodes matching the filters (their ancestors are kept too, so the
            // hierarchy stays navigable; sub-trees without matches are hidden).
            const bool filter_active = m_Filter.IsActive() || (m_VisibleLeafTypeMask & kAllLeafTypesMask) != kAllLeafTypesMask;
            std::unordered_set<const alm::gfx::SceneGraphNode*> visible_nodes;
            if (filter_active)
            {
                alm::gfx::SceneGraph::Walker filter_walker(*m_UI.GetScene()->GetSceneGraph());
                while (filter_walker)
                {
                    const alm::gfx::SceneGraphNode* node = *filter_walker;
                    const auto* leaf = node->GetLeaf() ? node->GetLeaf().get() : nullptr;
                    if (leaf &&
                        (m_VisibleLeafTypeMask & (1u << (size_t)leaf->GetType())) != 0 &&
                        m_Filter.PassFilter(node->GetName().c_str()))
                    {
                        for (const alm::gfx::SceneGraphNode* n = node; n; n = n->GetParent())
                            visible_nodes.insert(n);
                    }
                    filter_walker.Next();
                }
            }

            if (ImGui::BeginTable("##tree", 1, ImGuiTableFlags_RowBg))
            {
                alm::gfx::SceneGraph::Walker walker(*m_UI.GetScene()->GetSceneGraph());
                while (walker)
                {
                    alm::gfx::SceneGraphNode* node = *walker;

                    // Hidden by the filters: skip the whole sub-tree. NextSibling may ascend
                    // (negative depth) when the node is the last child: pop the tree nodes of
                    // the ancestors being left behind.
                    if (filter_active && !visible_nodes.contains(node))
                    {
                        const int depth = walker.NextSibling();
                        for (int i = depth; i < 0; ++i)
                        {
                            ImGui::TreePop();
                            ImGui::PopID();
                        }
                        continue;
                    }

                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::PushID((const void*)node);

                    // Force-expand ancestors so the selected row is actually rendered
                    if (m_ScrollToSelectedNode && std::find(m_ExpandAncestors.begin(), m_ExpandAncestors.end(), node) != m_ExpandAncestors.end())
                        ImGui::SetNextItemOpen(true, ImGuiCond_Always);

                    ImGuiTreeNodeFlags tree_flags = ImGuiTreeNodeFlags_None;
                    tree_flags |= ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;// Standard opening mode as we are likely to want to add selection afterwards
                    tree_flags |= ImGuiTreeNodeFlags_NavLeftJumpsToParent;  // Left arrow support
                    tree_flags |= ImGuiTreeNodeFlags_SpanFullWidth;         // Span full width for easier mouse reach
                    tree_flags |= ImGuiTreeNodeFlags_DrawLinesToNodes;      // Always draw hierarchy outlines
                    tree_flags |= ImGuiTreeNodeFlags_DefaultOpen;
                    if (m_SelectedNode && m_SelectedNode.get() == node)
                        tree_flags |= ImGuiTreeNodeFlags_Selected;
                    if (node->GetChildrenCount() == 0)
                        tree_flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_Bullet;

                    bool node_open = ImGui::TreeNodeEx("", tree_flags, "%s", node->GetName().c_str());

                    // Make an additional PopID here in case the node was no open because it will not be done in the depth 'while'
                    if (!node_open)
                        ImGui::PopID();

                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
                        SetSelectedNode(node->weak_from_this());

                    if (m_ScrollToSelectedNode && node == m_SelectedNode.get())
                    {
                        ImGui::SetScrollHereY(0.5f);   // centra la fila; 0.f = arriba
                        m_ScrollToSelectedNode = false;
                        m_ExpandAncestors.clear();
                    }

                    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                    {
                        if (m_SelectedNode->HasBounds(gfx::SceneContentType::Meshes))
                        {
                            auto camera = m_UI.GetUIRenderView()->GetCamera();
                            const alm::aabox3f& bounds = m_SelectedNode->GetWorldBounds(gfx::SceneContentType::Meshes);
                            camera->Frame(bounds);
                        }
                    }

                    int depth = 0;
                    if (node_open)
                        depth = walker.Next();
                    else
                        // plus one because TreeNodeEx returned false, was not pushed, therefore we want to avoid pop
                        depth = walker.NextSibling() + 1;
                    while (depth < 1)
                    {
                        ImGui::TreePop();
                        ImGui::PopID();
                        ++depth;
                    }
                }
                ImGui::EndTable();
                m_ScrollToSelectedNode = false;
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();

    // Right side
    ImGui::SameLine();
    if (ImGui::BeginChild("##world_outliner_panel_right", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_AlwaysVerticalScrollbar))
    {
        if (const auto& node = m_SelectedNode)
        {
            ImGui::Text("%s", node->GetName().c_str());
            ImGui::Separator();

            if (ImGui::CollapsingHeader("Node", ImGuiTreeNodeFlags_DefaultOpen))
            {
                ImGui::SeparatorText("Local transform");
                {
                    const alm::gfx::Transform& localTransform = node->GetLocalTransform();
                    ImGui::Text("Position");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputFloat3("##localTrans", (float*)&(localTransform.GetTranslation()), "%.3f", ImGuiInputTextFlags_ReadOnly);
                    ImGui::Text("Rotation");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputFloat4("##localRot", (float*)&(localTransform.GetRotation()), "%.3f", ImGuiInputTextFlags_ReadOnly);
                    ImGui::Text("Scale");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputFloat3("##localScale", (float*)&(localTransform.GetScale()), "%.3f", ImGuiInputTextFlags_ReadOnly);
                }

                ImGui::SeparatorText("World transform");
                {
                    const alm::gfx::Transform worldTransform{ node->GetWorldTransform() };
                    ImGui::Text("Position");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputFloat3("##worldTrans", (float*)&(worldTransform.GetTranslation()), "%.3f", ImGuiInputTextFlags_ReadOnly);
                    ImGui::Text("Rotation");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputFloat4("##worldRot", (float*)&(worldTransform.GetRotation()), "%.3f", ImGuiInputTextFlags_ReadOnly);
                    ImGui::Text("Scale");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputFloat3("##worldScale", (float*)&(worldTransform.GetScale()), "%.3f", ImGuiInputTextFlags_ReadOnly);
                }

                if (alm::has_any_flag(node->GetContentFlags(), alm::gfx::SceneContentFlags::Meshes))
                {
                    ImGui::SeparatorText("Mesh Bounds");
                    {
                        const alm::aabox3f& bbox = node->GetWorldBounds(alm::gfx::SceneContentType::Meshes);
                        ImGui::Text("Min");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputFloat3("##meshBboxMin", (float*)&(bbox.min), "%.3f", ImGuiInputTextFlags_ReadOnly);
                        ImGui::Text("Max");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputFloat3("##meshBboxMax", (float*)&(bbox.max), "%.3f", ImGuiInputTextFlags_ReadOnly);
                    }
                }

                if (alm::has_any_flag(node->GetContentFlags(), alm::gfx::SceneContentFlags::SpotLights))
                {
                    ImGui::SeparatorText("Spot Light Bounds");
                    {
                        const alm::aabox3f& bbox = node->GetWorldBounds(alm::gfx::SceneContentType::SpotLights);
                        ImGui::Text("Min");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputFloat3("##lightBboxMin", (float*)&(bbox.min), "%.3f", ImGuiInputTextFlags_ReadOnly);
                        ImGui::Text("Max");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputFloat3("##lightBboxMax", (float*)&(bbox.max), "%.3f", ImGuiInputTextFlags_ReadOnly);
                    }
                }

                ImGui::SeparatorText("ContentFlags");
                {
                    const alm::gfx::SceneContentFlags flags = node->GetContentFlags();
                    ImGui::BeginTable("##flags", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoBordersInBody);
                    ImGui::TableSetupColumn("cb0", ImGuiTableColumnFlags_WidthFixed, 0.0f);
                    ImGui::TableSetupColumn("txt0", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                    ImGui::TableSetupColumn("cb1", ImGuiTableColumnFlags_WidthFixed, 0.0f);
                    ImGui::TableSetupColumn("txt1", ImGuiTableColumnFlags_WidthStretch, 1.0f);

                    auto flagCell = [](const char* label, bool value)
                        {
                            ImGui::PushID((const void*)label);
                            ImGui::BeginDisabled();
                            ImGui::TableNextColumn();
                            ImGui::Checkbox("##cb", &value);
                            ImGui::TableNextColumn();
                            ImGui::TextUnformatted(label);
                            ImGui::EndDisabled();
                            ImGui::PopID();
                        };

                    // First row
                    ImGui::TableNextRow();
                    flagCell("Meshes", alm::has_any_flag(flags, alm::gfx::SceneContentFlags::Meshes));
                    flagCell("DirLights", alm::has_any_flag(flags, alm::gfx::SceneContentFlags::DirectionalLights));

                    // Second row
                    ImGui::TableNextRow();
                    flagCell("ShadowCasters", alm::has_any_flag(flags, alm::gfx::SceneContentFlags::ShadowCasters));
                    flagCell("PointLights", alm::has_any_flag(flags, alm::gfx::SceneContentFlags::PointLights));

                    // Third row
                    ImGui::TableNextRow();
                    flagCell("Animations", alm::has_any_flag(flags, alm::gfx::SceneContentFlags::Animations));
                    flagCell("SpotLights", alm::has_any_flag(flags, alm::gfx::SceneContentFlags::SpotLights));

                    // Four row
                    flagCell("Cameras", alm::has_any_flag(flags, alm::gfx::SceneContentFlags::Cameras));

                    ImGui::EndTable();
                }
            }

            auto* leaf = node->GetLeaf() ? node->GetLeaf().get() : nullptr;
            if (leaf)
            {
                switch (leaf->GetType())
                {
                case alm::gfx::SceneGraphLeaf::Type::MeshInstance:
                    BuildMeshInstanceLeaf(&m_UI, alm::checked_cast<const alm::gfx::MeshInstance*>(leaf));
                    break;
                case alm::gfx::SceneGraphLeaf::Type::Camera:
                {
                    auto* renderView = m_UI.GetUIRenderView();
                    BuildCameraLeaf(alm::checked_cast<alm::gfx::SceneCamera*>(leaf), renderView ? renderView->GetCamera().get() : nullptr);
                    break;
                }
                case alm::gfx::SceneGraphLeaf::Type::DirectionalLight:
                    BuildDirLightLeaf(alm::checked_cast<alm::gfx::SceneDirectionalLight*>(leaf));
                    break;
                case alm::gfx::SceneGraphLeaf::Type::PointLight:
                    BuildPointLightLeaf(alm::checked_cast<alm::gfx::ScenePointLight*>(leaf));
                    break;
                case alm::gfx::SceneGraphLeaf::Type::SpotLight:
                    BuildSpotLightLeaf(alm::checked_cast<alm::gfx::SceneSpotLight*>(leaf));
                    break;
                case alm::gfx::SceneGraphLeaf::Type::Heightmap:
                    BuildHeightmapLeaf(alm::checked_cast<const alm::gfx::SceneHeightmap*>(leaf));
                    break;
                default:
                    assert(0);
                }
            }
        }
    }

    ImGui::EndChild();
    EndUIWindow();
}

void alm::fw::WorldOutlinerWindow::BuildViewportPicking()
{
    // Deselects and raycasts the 3D viewport at the given mouse position (window-relative).
    auto trySelectAt = [this](const float2& mousePos) -> std::optional<gfx::RaycastHit>
    {
        SetSelectedNode(nullptr);

        auto scene = m_UI.GetScene();
        auto sceneGraph = scene ? scene->GetSceneGraph() : nullptr;
        auto renderView = m_UI.GetUIRenderView();
        auto camera = renderView ? renderView->GetCamera() : nullptr;
        if (!sceneGraph || !camera)
            return {};

        // The 3D viewport is the dockspace central node, NOT the whole OS window:
        // docked panels and the status bar shift/shrink it. The camera aspect is
        // also built from this rect (RenderView::SetBackbufferViewport), so the ray
        // must be built in the very same space.
        auto centralViewport = m_UI.GetCentralViewport();
        if (!centralViewport)
            return {};

        const auto& [viewportOrigin, viewportSize] = *centralViewport;
        const float2 localPos = mousePos - float2{ (float)viewportOrigin.x, (float)viewportOrigin.y };
        if (localPos.x < 0.f || localPos.y < 0.f ||
            localPos.x >= (float)viewportSize.x || localPos.y >= (float)viewportSize.y)
            return {}; // Click outside the 3D viewport

        auto [origin, dir] = camera->ScreenToWorldRay(
            uint2{ (uint32_t)localPos.x, (uint32_t)localPos.y },
            uint2{ (uint32_t)viewportSize.x, (uint32_t)viewportSize.y });

        gfx::RaycastHit hit{};
        if (!sceneGraph->Raycast(origin, dir, hit))
            return {};

        return hit;
    };

    // Right-click on the 3D viewport: the dockspace PassthruCentralNode registers a hit-test hole
    // so the viewport counts as "void" (no hovered ImGui window). Ignore right-drag releases
    // (camera controls). A double right-click opens the World Outliner on the selected node.
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Right) &&
        !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow))
    {
        float mouseX = 0.f, mouseY = 0.f;
        SDL_GetMouseState(&mouseX, &mouseY); // window-relative; trySelectAt converts it to viewport space
        auto hitResult = trySelectAt({ (int)mouseX, (int)mouseY });
        if (hitResult)
        {
            SetSelectedNode(hitResult->Node->weak_from_this());

            // NOTE: IsMouseDoubleClicked() is only valid on the press frame of the second click
            // (io.MouseClickedCount is zeroed every frame and only filled on clicks). On this
            // release frame, read the persistent click counter instead (stays valid after release).
            if (ImGui::GetIO().MouseClickedLastCount[ImGuiMouseButton_Right] >= 2)
                OpenWithSelectedNodeFocus();
        }
        else
        {
            SetSelectedNode(nullptr);
        }
    }
}

