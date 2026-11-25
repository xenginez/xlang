#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

int main(int argc, char **argv)
{
	if (argc != 2 || strcmp(argv[1], "spaced \"argument\"\\") != 0)
		return 9;
#ifdef _WIN32
	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
	_setmode(_fileno(stderr), _O_BINARY);
#endif
	unsigned char buffer[4096];
	memset(buffer, 165, sizeof(buffer));
	for (int i = 0; i < 32; ++i)
		if (fwrite(buffer, 1, sizeof(buffer), stderr) != sizeof(buffer))
			return 10;
	size_t count;
	while ((count = fread(buffer, 1, sizeof(buffer), stdin)) != 0)
		if (fwrite(buffer, 1, count, stdout) != count)
			return 11;
	return ferror(stdin) ? 12 : 7;
}
