import io

public namespace fs {
	public enum copy_t {
		none,
		overwrite_existing,
		skip_existing,
		recursive,
		copy_symlinks,
		skip_symlinks,
		directories_only,
	}

	public enum permission_t {
		owner_read = 1 << 0,
		owner_write = 1 << 1,
		owner_execute = 1 << 2,
		group_read = 1 << 3,
		group_write = 1 << 4,
		group_execute = 1 << 5,
		others_read = 1 << 6,
		others_write = 1 << 7,
		others_execute = 1 << 8,
		all = 	owner_read | owner_write | owner_execute |
				group_read | group_write | group_execute |
				others_read | others_write | others_execute
	}

	public class path {
		p.root_name();      // 根名称 (如 "C:")
		p.root_directory(); // 根目录 (如 "/")
		p.root_path();      // 根路径
		p.relative_path();  // 相对路径部分
		p.parent_path();    // 父路径
		p.filename();       // 文件名 (含扩展名)
		p.stem();           // 文件名 (不含扩展名)
		p.extension();      // 扩展名

		p.replace_filename("new.txt");
		p.make_preferred(); // 转换为适合当前系统的分隔符

		p.empty();          // 是否为空路径
		p.has_extension();  // 是否有扩展名
		p.is_absolute();    // 是否绝对路径
		p.is_relative();    // 是否相对路径

		is_directory(p);
		is_regular_file(p);
		is_symlink(p);
		is_block_file(p);
		is_character_file(p);
		is_fifo(p);
		is_socket(p);
		is_other(p);
		exists(p);          // 是否存在

		permissions();
		last_write_time();  // 最后修改时间
		last_access_time(); // 最后访问时间
		creation_time();    // 创建时间 (Windows)

		file_size();      	// 文件大小
		hard_link_count()	// 硬链接数
	}

	public class file : io.stream {

	}

fs::enum_directory()
fs::enum_recursive_directory()

fs::create_directory("new_dir");
fs::create_directories("a/b/c");  // 递归创建
fs::create_hard_link("source", "link");      // 硬链接
fs::create_symlink("target", "symlink");     // 符号链接 (相对)
fs::create_directory_symlink("target_dir", "dir_symlink"); // 目录符号链接

fs::copy("source.txt", "dest.txt");
fs::copy("source.txt", "dest.txt", fs::copy_options::overwrite_existing);

fs::rename("old.txt", "new.txt");  // 移动/重命名
fs::rename("dir1", "dir2");        // 目录也可用

fs::remove("file.txt");            // 删除文件或空目录
fs::remove_all("directory");       // 递归删除目录及其内容
}