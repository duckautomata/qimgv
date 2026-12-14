#include "fsentry.h"
#include <QFileInfo>

FSEntry::FSEntry() {}

FSEntry::FSEntry(const QString &path) {
    std::error_code error; // a lost connection, for example, must not end the program
    std::filesystem::directory_entry stdEntry(toStdString(path), error);
    QString name = QFileInfo(path).fileName();
    if(stdEntry.is_directory(error)) {
        try {
            this->name = name;
            this->path = path;
            this->isDirectory = true;
        } catch(const std::filesystem::filesystem_error &err) {}
    } else {
        try {
            this->name = name;
            this->path = path;
            this->isDirectory = false;
            this->size = stdEntry.file_size();
            this->modifyTime = stdEntry.last_write_time();
        } catch(const std::filesystem::filesystem_error &err) {}
    }
}

FSEntry::FSEntry(QString _path, QString _name, std::uintmax_t _size, std::filesystem::file_time_type _modifyTime,
                 bool _isDirectory)
    : path(_path), name(_name), size(_size), modifyTime(_modifyTime), isDirectory(_isDirectory) {}
FSEntry::FSEntry(QString _path, QString _name, std::uintmax_t _size, bool _isDirectory)
    : path(_path), name(_name), size(_size), isDirectory(_isDirectory) {}
FSEntry::FSEntry(QString _path, QString _name, bool _isDirectory)
    : path(_path), name(_name), isDirectory(_isDirectory) {}
bool FSEntry::operator==(const QString &anotherPath) const {
    return this->path == anotherPath;
}
