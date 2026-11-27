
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

