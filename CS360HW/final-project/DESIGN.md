
## Overview

#### Description
A mini ftp system that utilizes the UNIX TCP/IP sockets interface. There are two programs which act as the client or the server. 

### Client Command Line Interface
```shell
./myftp <IP/host>
```
The client program takes only an IP or a host name for the server to connect to.
### Server Command Line Interface
```shell
./myftpserve 
```
The server program takes no command line arguments

### User Commands
Once a connection is established, the user will be prompted to enter commands via standard input in the format:
```
<cmd> <arg1> <arg2> ... <argn>
```

Where each token is separated by one or more white space character and the line is terminated by a newline. Note that the first token can be preceded by spaces. Spaces are defined as any character where `isspace()` is true. Commands and arguments are case sensitive.

The user commands are the following:
- `exit`: terminate the client and server session
- `cd <pathname>`: Change the local CWD.
	- Errors when:
		1. `pathname` does not exit
		2. `pathname` is not readable
- `rcd <pathname>`: Change the remote CWD.
	- Errors when:
		1. `pathname` does not exist
		2. `pathname` is not readable
- `ls`: Executes `ls -l` locally and displays the output 20 lines at a time.
- `rls`: Executes `ls -l` remotely and displays the output 20 lines at a time.
- `get <pathname>`: Retrieve `<pathname>` from the server and store it locally in the CWD.
	- Errors when:
		1. `pathname` does not exist
		2.  `pathname` is not readable
		3. `pathname` is not a regular file
		4. The file cannot be created or opened in the local CWD.
- `put <pathname>`: Retrieve `<pathname>` from the client and store it remotely in the CWD.
	- Errors when:
		1. `pathname` does not exist
		2.  `pathname` is not readable
		3. `pathname` is not a regular file
		4. The file cannot be created or opened in the remote CWD.
- `show <pathname>`: Retrieve the contents of `<pathname>` from the server and write it to the client's stdout 20 lines at a time.
	- Errors when:
		1. `pathname` does not exist
		2. `pathname` is not a regular file
		3. `pathname` is not readable

### Server Commands
Once a connection is established, the server process will attempt to read commands from the control connection in the format:
```
<cmd_char><arg>
```
Where each command is a single character followed by a parameter with no spaces before, after, or within. The command is terminated with either EOF or a new line.

The server commands are the following:
- `D`: Establish a data connection
	- Response: `<port>\n`
- `C<pathname>`: Change directory
- `L`: List directory using `ls -l`
	- Note: All errors transmitted from `ls -l` along dataline?
	- Errors when:
		1. A data connection is not currently live
- `G<pathname>`: Get a file
	- Errors when:
		1. A data connection is not currently live
		2. The fill cannot be opened or read by the server
- `P<pathname>`: Put a file
	- Errors when:
		1. The file already exists
		2. The file cannot be opened for writing
- `Q`: Quit

All commands should acknowledge with `A` or `E<error>`
## DESIGN AND NOTES
---
### Commands
There are five categories of commands that require different parsing and executing

#### 1. Client Local Normal Commands
These are commands that are executed directly using `exec`. The two for this assignment are `ls` and `cd`. These commands may require **aliasing** (`ls -> ls -l`).

**Command Flow**
1. Alias the command to get the correct CLI equivalent
2. execute the command with `exec`
#### 2. Client Local Special Commands
These are commands that require manual implementation to execute. The specific example for this is `exit`, but parts of `get` and `put` require manual implementation too.

#### 3. Client Remote Commands
These are commands that execute some commands remotely and then read or write from a remote connection. Examples are `rls`, `get`, `put`, etc.  These commands can be broken into a remote and local part, where the local part is either a type 1 or type 2 command.

For example:
`rls` can be broken into executing `ls -l` on the server, and piping the response into `more` locally

**Command Flow**
1. Alias the command into a remote shell equivalent
	- `rls`-> `remote L > more -20`
	- `rcd`-> `remote `
#### 4. Server Normal Commands
These are commands that can be read from the control line and executed directly using exec and piped back to the client over the data line. For this assignment, `L` is the only command in this categeory.

#### 5. Server Special Commands
These are commands that require manual implementation to execute, and errors are handled via the control line. All server commands besides `L` fall into this category.

### General idea

The client command line will function as a standard UNIX shell with added features. To execute a remote command, the shell will look for a `sr` token, followed by commands, followed by a `er` token. Anything between the start and end tokens will be sent to the remote shell.

Each side has it's own parser and execution functions. The biggest difference is that the server will need to pipe input/output from the data line.

The client side has a normal execution function, where it runs a command locally and errors are handled via **stdout** and the executed program. It will also have a remote execution function, that controls the server shell and manages errors from the control line. A third special execution function will be used to execute shell specific commands.

 A user input can be represented list of sequential commands that will each be executed in parallel and piped together. We will represent a command using a `cmd_obj`. The `cmb_obj` contains information about the command type (`cmd_type`), it's input and output file descriptors, cmd name, and arguments. The cmd_type will determine how the command is executed.

``` c
enum cmd_type {
	REMOTE_EXECUTE,
	LOCAL_EXECUTE,
	SPECIAL_LOCAL_EXECUTE	
};

struct _cmd_obj {
	cmd_type type;
	int fds[2];
	union {
		struct {
		char cmd[256];
		char (*args)[256];
		}
		char* cmd_set[1024];
	} cmd_spec;
} cmd_obj;


cmds = [
{.cmd_type = REMOTE_EXECUTE, [-1, 3], .cmd_spec = { .cmd_set = "ls -l" }, // sr ls -l er
{.cmd_type = LOCAL_EXECUTE, [4, 5], "grep", ["grep", ""text""]} // grep "txt"
{.cmd_type = LOCAL_EXECUTE, [5, 1], "more",  ["more", "-20"]} // more -20
]

fshell_remote_execute(cmds[0]);
fshell_local_execute(cmds[1]);
fshell_local_executre(cmds[2]);

```


### Command to Execution Pipeline

A command entered by the user (client side) will follow `Lex -> Preprocess -> Parse -> Pipe -> Execute`.

#### 1. Lexer and Preprocessor
The lexer will turn the input string into a list of tokens, classified as `WORD`, `PIPE`, or `PAREN`.

Given the input string `(ls -l) | more -20` the lexer will produce:

`['(', 'ls', '-l', ')', '|', 'more', '-20']`

Given the input string `(ls -l) | more -20` the lexer will produce:

with classifications:
`[PAREN, WORD, WORD, PAREN, PIPE, WORD, WORD]`
#### 2. Preprocessor
The preprocessor will take the lexer's tokens and check for `WORD`s for aliases. If one is found, the alias is lexed and spliced into the 

#### 1. Parse
Parsing will:
- Alias commands (`ls` => `ls -l`, `rls`=>  `sr ls -l er`
- 



#### Thoughts

It would be nice to be able to just execute a command on the server, and get a file descriptor where the output will be.

`fshell_exec(cmd)` parses and executes a user command
`fshell_parse(cmd)` parses a user command into fshell equivalents
`fshell_remote_exec(cmd)` returns a FD for the output of the command, -1 for no output, and -2 for error.

`fshell_local_exec(cmd, params, fdin, fdout)` executes a command locally.

So the flow for `rls` would be:
1. `fshell_exec('rls')`
2. `fshell_parse('rls')` -> `remote L > more -20`
3. `fshell_remote_exec('L')` -> `fd`
4. `fshell_local_exec('more', {'more', -20', '\0'}, fd, stdout)` -> done

For a local only command like `ls`:
1. `fshell_exec('ls')`
2. `fshell_parse('ls') -> ls -l | more -20`
3. `fshell_create_pipe` -> `[in, out]`
4. `fshell_local_exec('ls', {'ls', '-l'}, stdin, in)`
5. `fshell_local_exec('more', {'more', -20', '\0'}, out, stdout)` -> done

In a command chain, only one `remote ... >` section can be present.


`remote L` > `more -20`

### Local Shell

Each client shell function will print errors to stdout at the call site and return an error sentinel to callers so they can exit the subroutine gracefully.

#### `int fshell_client_exec(char* cmd)`

Executes a command. This the top level entry point for running `fshell` commands.  The control flow is:
1. Parse CMD
2. Create pipes if needed
3. Create data line if needed
4. Execute commands locally and request remote execution

##### Psuedocode
```
fshell_client_exec(cmd) 
	tokens = fshell_client_parse(cmd)
	
	pipes = []
	
	// Create pipes	
	for token in tokens:
		if token remote out pipe:
			add fshell_client_remote_pipe() add -1
		if token remote out pipe:
			add -1 add fshell_client_remote_pipe()
		if token pipe:
			pipes add pipe()
	
	pipes add at 0: STDIN
	pipes add at end: STDOUT
	
	// At this point, pipes is at least [STDIN, STDOUT]
	
	out_index = 1
	
	for token, token_index in tokens:
		if token remote pipe or pipe:
			continue
		
		if token 'sr':
			end_index = find 'er'
			fshell_remote_exec(tokens[sr], end_index - token_index)
			out_index += 2
			advance to end_index + 1
		
		// Local commands
		
		
		
		
		
	
		
		
		
	
	


```


Each command is a CMD object. It contains it's stdin and stdout fd. Remote commands ALWAYS execute with a data line active, created WITHIN the fshell_client_remote_exec() function. By default, this command will forward the data line output to the stored output in the command object.


Example:

	

#### `char** fshell_client_parse(char* cmd)`

Takes a string based cmd and breaks it into individual command line arguments for `fshell` to execute. Aliases are also applied here. The parser enforces command rules, for example the parsed command can only have one remote pipe `>` and if a remote pipe exists after a normal command, it must be the last command. Null indicates failure. The token array is null terminated

Examples:

`cd foo/bar` => `{'cd', 'foo/bar'}`
`rcd foo/bar`=> `{'remote', 'Cfoo/bar'}`
`ls`=> `{'ls', '-l', '|', 'more', '-20'}`
`rls`=> `{'remote', 'L', '>', 'more', '-20'}`

#### `void fshell_client_exec(char* cmd, char** params, int in, int out)`

Acts like a wrapper around exec and handles assigning `stdin` and `stdout`

#### `int fshell_client_remote_pipe()`
Creates a data line by calling the `D` command on the server, -1 indicates failure.



