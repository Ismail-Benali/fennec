func io_read(string path) -> string {
    return read_file(path)
}

func io_write(string path, string text) -> bool {
    return write_file(path, text)
}

func io_exists(string path) -> bool {
    return file_exists(path)
}

func io_append(string path, string text) -> bool {
    return append_file(path, text)
}
