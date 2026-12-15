#include <dlfcn.h>
#include <gtk/gtk.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include "DebugLog.h"
#include "EmbeddedIcon.h"
#include "Installation.h"
#include "Launcher.h"
#include "WebViewWindow.h"

namespace {

bool showGtkError(const std::string& message)
{
    using InitCheck = gboolean (*)(int*, char***);
    using MessageDialogNew = GtkWidget* (*)(GtkWindow*, GtkDialogFlags, GtkMessageType, GtkButtonsType, const gchar*, ...);
    using SetTitle = void (*)(GtkWindow*, const gchar*);
    using Run = gint (*)(GtkDialog*);
    using Destroy = void (*)(GtkWidget*);

    void* library = dlopen("libgtk-3.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!library) {
        return false;
    }
    const auto initCheck = reinterpret_cast<InitCheck>(dlsym(library, "gtk_init_check"));
    const auto newDialog = reinterpret_cast<MessageDialogNew>(dlsym(library, "gtk_message_dialog_new"));
    const auto setTitle = reinterpret_cast<SetTitle>(dlsym(library, "gtk_window_set_title"));
    const auto run = reinterpret_cast<Run>(dlsym(library, "gtk_dialog_run"));
    const auto destroy = reinterpret_cast<Destroy>(dlsym(library, "gtk_widget_destroy"));
    if (!initCheck || !newDialog || !setTitle || !run || !destroy || !initCheck(nullptr, nullptr)) {
        return false;
    }

    GtkWidget* dialog = newDialog(nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", message.c_str());
    setTitle(reinterpret_cast<GtkWindow*>(dialog), "GWToolbox - Error");
    run(reinterpret_cast<GtkDialog*>(dialog));
    destroy(dialog);
    return true;
}

}

void showError(const std::string& message)
{
    logLine("error: " + message);
    std::fprintf(stderr, "%s\n", message.c_str());
    showGtkError(message);
}

int main(int argc, char** argv)
{
    bool quiet = false;
    bool replace = false;
    std::string arguments;
    for (int i = 0; i < argc; ++i) {
        arguments += std::string(" ") + argv[i];
    }
    const char* appimage = std::getenv("APPIMAGE");
    logLine("launcher start:" + arguments + ", APPIMAGE " + (appimage ? appimage : "(not set)"));
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "/localdll") == 0) {
            SetLocalDllOnly(true);
        }
        else if (std::strcmp(argv[i], "/quiet") == 0) {
            quiet = true;
        }
        else if (std::strcmp(argv[i], "/replace") == 0 || std::strcmp(argv[i], "--replace") == 0) {
            replace = true;
        }
    }

    try {
        setApplicationIcon(embeddedAppIcon());
    }
    catch (const std::exception&) {
    }

    if (quiet) {
        return InjectQuietly(replace);
    }
    return RunLauncher();
}
