if [[ ! -v VTOP ]]; then
  echo "Error: VTOP ENV variable not set"
  exit 1
fi

user=$(whoami)
new_locker=

for arg in "$@"; do
  if [ $arg == "-l"]; then
    new_locker=$user
    continue
  fi

  if [ ! -f "$VTOP/src/$arg" ]; then
    echo "File $arg does not exist in repository"
    inue
  fi
  
  source("$VTOP/src/$arg/state")

  if [[ -n $locker && $locker != $user ]]; then
    ---





done
