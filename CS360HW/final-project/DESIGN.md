S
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




















# Failed Design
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

The client command line will function as a standard UNIX shell with added features. To execute a remote command, the shell will look for a `(` token, followed by commands, followed by a `)` token. Anything between the start and end tokens will be sent to the remote shell.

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
{.cmd_type = REMOTE_EXECUTE, [-1, 3], .cmd_spec = { .cmd_set = "ls -l" }, // (ls -l)
{.cmd_type = LOCAL_EXECUTE, [4, 5], "grep", ["grep", ""text""]} // grep "txt"
{.cmd_type = LOCAL_EXECUTE, [5, 1], "more",  ["more", "-20"]} // more -20
]

fshell_remote_execute(cmds[0]);
fshell_local_execute(cmds[1]);
fshell_local_executre(cmds[2]);

```


### Command to Execution Pipeline

A command entered by the user (client side) will follow `Lex -> Preprocess -> Parse -> Pipe -> Execute`.

#### 1. Lexer
The lexer will turn the input string into a list of tokens, classified as `WORD`, `PIPE`, or `PAREN`.

Given the input string `(ls -l) | more -20` the lexer will produce:

`['(', 'ls', '-l', ')', '|', 'more', '-20']`
with classifications:
`[PAREN, WORD, WORD, PAREN, PIPE, WORD, WORD]`

#### 2. Preprocessor
The preprocessor will take the lexer's tokens and check for `WORD`s for aliases. If one is found, the alias is lexed and spliced into the token array.

#### 3. Parser
Parsing will classify and convert tokens into `cmd_obj`'s, which will contain input and output file descriptors (initialized to `[STDIN, STDOUT]`), command type, and either a command with parameters, or a set of commands with their parameters (remote command). Parsing will also ensure that a remote command either comes first or last (since they are one sided).

#### 4. Piping
Piping will create pipes for each command in the set, at this point the order of the command array is the execution order of the commands. For remote commands, a pipe is created to pipe in/out of the data line. The data line is handled by the remote execution function, and all data will be forwarded through the pipe from the dataline (or vice versa).

#### 5. Execution
Execution operates on the finalized CMD array, and each command is ran in parallel. Commands will be dispatched according to their classification in the `cmd_obj`.

- Remote Execution -> `fshell_execute_remote()`
- Local Execution -> `fshell_execute_local()`
- Local Special Execution -> `fshell_execute_local_special()`













