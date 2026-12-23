#include "EditorInput.h"

#include <cmath>

#include <Log/ILogSystem.h>
#include <ECS/ExecuteContext.h>
#include <Hierarchy/HierarchyComponent.h>
#include <Service/Service.h>

#include <Feature/Camera/Components.h>
#include <Feature/Transform/Components.h>
#include <Math/MathUtils.h>
#include <Render/Picking/PickingBus.h>
#include <UI/UIBaseSystem.h>

namespace Editor
{
    using namespace Spark;
    using namespace Spark::Input;

    void EditorInputSystem::InitInternal()
    {
        InputEventBus::Handler::BusConnect(InputBusId::Editor);
        TickBus::Handler::BusConnect();
        FindOrCreateEditorCamera();
    }

    void EditorInputSystem::ShutdownInternal()
    {
        TickBus::Handler::BusDisconnect();
        if (InputEventBus::Handler::BusIsConnectedId(InputBusId::Editor))
        {
            InputEventBus::Handler::BusDisconnect(InputBusId::Editor);
        }
    }

    void EditorInputSystem::FindOrCreateEditorCamera()
    {
        auto& world = *WorldExecuteContext::Current();

        // The one camera outside the scene graph is this one: the viewport camera is the
        // editor's own furniture, so it is neither saved nor cleared with the scene.
        auto view = world.GetView<Camera::CameraComponent, Transform::TransformComponent>(
            Exclude<Hierarchy>);
        view.each([&](Entity entity, const Camera::CameraComponent&, const Transform::TransformComponent&)
        {
            m_editorCamera = entity;
        });
        if (m_editorCamera != NullEntity)
        {
            LOG_INFO("[EditorInput] Found existing camera entity.");
            return;
        }

        m_editorCamera = world.CreateEntity("EditorCamera");
        world.Add<Transform::TransformComponent>(m_editorCamera, Transform::TransformComponent{});
        world.Add<Camera::CameraComponent>(m_editorCamera, Camera::CameraComponent{});
        LOG_INFO("[EditorInput] Created editor camera entity.");
    }

    void EditorInputSystem::OnMouseButtonEvent(MouseButtonEvent event)
    {
        if (event.button == MouseButton::Right)
        {
            m_mouseRightHeld = (event.state == InputState::Press);
            if (m_mouseRightHeld)
            {
                m_lastMouseX = event.xPos;
                m_lastMouseY = event.yPos;
            }
            return;
        }

        if (event.button == MouseButton::Left && event.state == InputState::Press)
        {
            RequestPick(event.xPos, event.yPos);
        }
    }

    void EditorInputSystem::OnMouseCursorPosEvent(MouseCursorPosEvent event)
    {
        if (!m_mouseRightHeld)
        {
            return;
        }

        float dx = event.xPos - m_lastMouseX;
        float dy = event.yPos - m_lastMouseY;
        m_lastMouseX = event.xPos;
        m_lastMouseY = event.yPos;

        if (m_editorCamera == NullEntity)
        {
            return;
        }

        auto& world = *WorldExecuteContext::Current();
        auto* transform = world.TryGet<Transform::TransformComponent>(m_editorCamera);
        if (!transform)
        {
            return;
        }

        transform->m_rotation.y += dx * m_rotateSpeed;
        transform->m_rotation.x += dy * m_rotateSpeed;

        const float pitchLimit = 89.f;
        transform->m_rotation.x = Math::Clamp(transform->m_rotation.x, -pitchLimit, pitchLimit);
    }

    void EditorInputSystem::OnMouseScrollEvent(MouseScrollEvent event)
    {
        if (m_editorCamera == NullEntity)
        {
            return;
        }

        auto& world = *WorldExecuteContext::Current();
        auto* transform = world.TryGet<Transform::TransformComponent>(m_editorCamera);
        if (!transform)
        {
            return;
        }

        const Math::Vector3 rotation(
            Math::Radians(transform->m_rotation.x),
            Math::Radians(transform->m_rotation.y),
            Math::Radians(transform->m_rotation.z));
        const Math::Quaternion orientation = Math::QuaternionFromEuler(rotation);
        const Math::Vector3 forward = Math::Normalize(
            Math::QuaternionToMatrix3X3(orientation) * Math::Vector3(0.f, 0.f, 1.f));
        transform->m_position += forward * (event.yOffset * m_scrollMoveSpeed);
    }

    void EditorInputSystem::OnKeyboardEvent(KeyboardEvent event)
    {
        bool pressed = (event.state != InputState::Release);
        switch (event.button)
        {
        case Key::AlphanumericW: m_keyW = pressed; break;
        case Key::AlphanumericA: m_keyA = pressed; break;
        case Key::AlphanumericS: m_keyS = pressed; break;
        case Key::AlphanumericD: m_keyD = pressed; break;
        case Key::AlphanumericQ: m_keyQ = pressed; break;
        case Key::AlphanumericE: m_keyE = pressed; break;
        default: break;
        }
    }

    void EditorInputSystem::OnTick(const Spark::FrameTime& time)
    {
        if (m_editorCamera == NullEntity)
        {
            return;
        }

        if (!m_keyW && !m_keyA && !m_keyS && !m_keyD && !m_keyQ && !m_keyE)
        {
            return;
        }

        auto& world = *WorldExecuteContext::Current();
        auto* transform = world.TryGet<Transform::TransformComponent>(m_editorCamera);
        if (!transform)
        {
            return;
        }

        float yawRad = Math::Radians(transform->m_rotation.y);

        Math::Vector3 forward(Math::Sin(yawRad), 0.f, Math::Cos(yawRad));
        Math::Vector3 right(Math::Cos(yawRad), 0.f, -Math::Sin(yawRad));
        Math::Vector3 up(0.f, 1.f, 0.f);

        Math::Vector3 movement(0.f);
        if (m_keyW) { movement += forward; }
        if (m_keyS) { movement -= forward; }
        if (m_keyD) { movement += right; }
        if (m_keyA) { movement -= right; }
        if (m_keyQ) { movement += up; }
        if (m_keyE) { movement -= up; }

        if (Math::Length(movement) > 0.f)
        {
            movement = Math::Normalize(movement);
        }

        transform->m_position += movement * (m_moveSpeed * time.m_realDeltaTime);
    }

    void EditorInputSystem::RequestPick(float screenX, float screenY)
    {
        if (m_editorCamera == NullEntity)
        {
            return;
        }

        auto* ui = Service<UI::UIBaseSystem>::Get();
        if (ui == nullptr)
        {
            return;
        }

        //! The rectangle the scene is rendered into, the one RenderSystem feeds the view. It is
        //! last frame's (the UI runs after this tick), which a click does not notice.
        const Math::Vector2Int viewOrigin = ui->GetFrameBufferPos();
        const Math::Vector2Int viewSize   = ui->GetFrameBufferSize();
        if (viewSize.x <= 0 || viewSize.y <= 0)
        {
            return;
        }

        const Math::Vector2 uv(
            (screenX - static_cast<float>(viewOrigin.x)) / static_cast<float>(viewSize.x),
            (screenY - static_cast<float>(viewOrigin.y)) / static_cast<float>(viewSize.y));
        if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f)
        {
            return;
        }

        auto& world = *WorldExecuteContext::Current();
        const auto* camera    = world.TryGet<Camera::CameraComponent>(m_editorCamera);
        const auto* transform = world.TryGet<Transform::WorldTransformMatrix>(m_editorCamera);
        if (camera == nullptr || transform == nullptr)
        {
            return;
        }

        const Math::Matrix4X4& matrix = transform->m_worldMatrix;
        const Math::Vector3 eye     = Math::Vector3(matrix[3]);
        const Math::Vector3 right   = Math::Vector3(matrix[0]);
        const Math::Vector3 up      = Math::Vector3(matrix[1]);
        // Left-handed: Math::PerspectiveFov is perspectiveLH, so a view looks down +Z.
        const Math::Vector3 forward = Math::Vector3(matrix[2]);

        const float aspect  = static_cast<float>(viewSize.x) / static_cast<float>(viewSize.y);
        const float tanHalf = std::tan(Math::Radians(camera->m_fov) * 0.5f);

        Render::PickRequest request;
        request.m_origin      = eye;
        request.m_direction   = Math::Normalize(forward
            + right * ((uv.x * 2.0f - 1.0f) * tanHalf * aspect)
            + up * ((1.0f - uv.y * 2.0f) * tanHalf));
        request.m_maxDistance = camera->m_clipEnd;

        Render::PickingBus::Broadcast(&Render::PickingBus::Events::OnPickRequest, request);
    }
}
