#include "Editor.h"

#include <VFS/ApplicationPath.h>
#include <Log/ILogSystem.h>
#include <Reflection/TypeRegistry.h>

#include <Window/GLFW/GlfwWindow.h>

#include "UI/EditorWindow.h"
#include "UI/EditorUI.h"
#include "UI/Private/EditorIcons.h"
#include "UI/Private/WelcomeScreen.h"
#include "Component/Reflect.h"

#include <Resource/AssetManagerInterface.h>
#include <VFS/FileSystem.h>


namespace Editor
{
    void SparkEditor::Init()
    {
        Spark::TypeRegistry::Register(Editor::Reflect);
        Spark::TypeRegistry::RegisterAll();

        // The welcome screen is what the editor opens on, so it is what the window is
        // sized for; it resizes to the editor's own size when dismissed.
        const Spark::Math::Vector2Int windowSize = WelcomeScreen::WindowSize();
        m_editorWindow = Spark::CreateSystem<Spark::Window::GlfwWindow>(
            windowSize.x, windowSize.y, "SparkEditor");
        m_editorWindow->Init();

        // A fixed-size splash until dismissed: no resize edges, and no double-click maximize.
        glfwSetWindowAttrib(static_cast<GLFWwindow*>(m_editorWindow->GetWindowHandle()),
                            GLFW_RESIZABLE, GLFW_FALSE);
        m_windowChrome.Install(m_editorWindow->GetNativeHandle());
        m_editorWindow->SetWindowSize(m_windowChrome.WindowSizeFor(windowSize));

        m_runtimeEngine = eastl::make_unique<Spark::SparkEngine>();
        m_runtimeEngine->SetUp();

        m_projectSystem = Spark::CreateSystem<ProjectSystem>();
        m_projectSystem->Init();

        m_editorUI = Spark::CreateSystem<EditorUI>(m_windowChrome);
        m_editorUI->Init();

        m_editorInput = Spark::CreateSystem<EditorInputSystem>();
        m_editorInput->Init();

        m_sceneCommands = Spark::CreateSystem<SceneCommandSystem>();
        m_sceneCommands->Init();

        {
            using namespace Spark;
            auto* fileSystem = Service<FileSystem>::Get();
            ASSERT(fileSystem, "FileSystem is unregistered.");
            fileSystem->Mount("editor", Spark::ExecutableRelativePath("Engine/Code/Editor/Asset"));

            auto* assetManager = Service<Resource::AssetManager>::Get();
            ASSERT(assetManager, "AssetManager is unregister.");
            assetManager->AssetRegistry();

            // Here rather than with the rest of the UI's setup: every icon lives under the
            // mount two lines up, and opening one before that mount exists fails.
            Icons::Load();
        }

        m_assetHandler = Spark::MakeUnique<AssetHandler>();
        m_componentAssetResolver = Spark::MakeUnique<ComponentAssetResolver>();
    }

    void SparkEditor::Start()
    {
        // Startup requests are applied before the first frame, outside any UI/render pass.
        m_projectSystem->ProcessPendingRequests();
        m_runtimeEngine->Run([&]()
        { 
            return m_editorWindow->ShouldClose(); 
        });
    }

    void SparkEditor::Close()
    {

    }
}