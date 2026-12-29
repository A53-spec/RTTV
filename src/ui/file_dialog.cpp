#include "ui/file_dialog.hpp"

#include "portable-file-dialogs.h"

struct FileDialog::Implementation {
    std::optional<pfd::open_file> open;
    std::optional<pfd::save_file> save;
};

FileDialog::FileDialog() : impl(std::make_unique<Implementation>()) {}

FileDialog::~FileDialog() {
    // Without this, the app would wait for the user to close the window
    if (impl->open && !impl->open->ready(0)) impl->open->kill();
    if (impl->save && !impl->save->ready(0)) impl->save->kill();
}

bool FileDialog::available() {
    return pfd::settings::available();
}

void FileDialog::open_file() {
    if (impl->open || impl->save) return;
    impl->open.emplace("Choose an image or a video", pfd::path::home(),
                       std::vector<std::string>{"Images and videos",
                                                "*.png *.jpg *.jpeg *.bmp *.gif *.tga *.ppm *.PNG *.JPG *.JPEG "
                                                "*.mp4 *.mkv *.webm *.mov *.avi *.m4v *.MP4 *.MOV", "All files", "*"});
}

void FileDialog::save_image(const std::string& default_name) {
    if (impl->open || impl->save) return;
    impl->save.emplace("Save the received image", pfd::path::home() + pfd::path::separator() + default_name,
                       std::vector<std::string>{"PNG image", "*.png"});
}

std::optional<std::string> FileDialog::file_to_open() {
    if (!impl->open || !impl->open->ready(0)) return {};

    const std::vector<std::string> files = impl->open->result();
    impl->open.reset();
    if (files.empty()) return {};
    return files[0];
}

std::optional<std::string> FileDialog::file_to_save() {
    if (!impl->save || !impl->save->ready(0)) return {};

    const std::string file = impl->save->result();
    impl->save.reset();
    if (file.empty()) return {};
    return file;
}
