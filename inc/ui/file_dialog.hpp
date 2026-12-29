#pragma once

#include <memory>
#include <optional>
#include <string>

/**
 * @class FileDialog
 * @brief File windows of the desktop. The app continues to run while they are open.
 */
class FileDialog {
    public:
        FileDialog();
        ~FileDialog(); // closes the window

        static bool available(); // false on a Linux without zenity or kdialog

        // Do nothing if a window is already open
        void open_file(); // image or video
        void save_image(const std::string& default_name);

        // Name of the chosen file, given once. Nothing while waiting or when cancelled
        std::optional<std::string> file_to_open();
        std::optional<std::string> file_to_save();
    private:
        struct Implementation; // hides the library, which is a big header
        std::unique_ptr<Implementation> impl;
};
