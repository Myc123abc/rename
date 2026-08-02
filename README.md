# rename
A command-line tool for renaming files using a sequence of text operations.

## Usage
```bash
rename <options>
```
The options as follow:
- **--path \<path\>** - Specifics the input directory path. Only files directly inside this directory are processed; subdirectories are ignored. 
- **--remove \<strings\>** - Removes specificed strings from the filename. Multiple strings can be provided.
- **--remove-next-word** - Removes the next word from the current position in the filename.
- **--goto \<string\>** - Moves the current position to the specified string in the filename.
- **--remove-to \<string\>** - Removes the characters from the current position up to the specified string.

## License
The following licenses are available:
- Public Domain
- MIT No Attribution
