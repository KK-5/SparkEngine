#include "Editor.h"

#include <cstring>

#include <EASTL/string.h>
#include <Service/Service.h>

#include "Project/ProjectSystem.h"

int main(int argc, char** argv)
{
    eastl::string projectRoot;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--project") == 0 && i + 1 < argc)
        {
            projectRoot = argv[++i];
        }
    }

    Editor::SparkEditor editor;
    editor.Init();

    if (!projectRoot.empty())
    {
        if (auto* projects = Spark::Service<Editor::IProjectSystem>::Get())
        {
            projects->RequestOpenProject(projectRoot);
        }
    }

    editor.Start();

    editor.Close();

    return 0;
}