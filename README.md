# Custom Unix Shell (C++)

A small POSIX-style shell, started from the CodeCrafters "Build Your Own Shell"
challenge.

## Features
- Builtins: `cd`, `pwd`, `echo`, `type`, `exit`
- External commands found through `PATH`, run with `fork` and `execv`
- Single quotes, double quotes and backslash escapes
- Redirection: `<`, `>`, `>>`, `2>`, `2>>`
- Multi-stage pipelines
- `cd` with absolute, relative and `~` paths

## Build and run (Linux, macOS or WSL)
```bash
g++ -std=c++23 src/main.cpp -o shell
./shell
```

## Not supported
Variables, globbing, `;`, `&&`, `||`, background jobs, job control, scripts and
`2>&1`. It is not a fully POSIX-compliant shell.
