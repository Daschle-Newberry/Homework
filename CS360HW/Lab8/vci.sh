if [[ ! -v VTOP ]]; then
  echo "Error: VTOP ENV variable not set"
  exit 1
fi

user=$(whoami)

for arg in "$@"; do
  if [ ! -f "$arg" ]; then
    echo "File $arg does not exist"
    continue
  fi
  
  if [ ! -d "$VTOP"/src/"$arg" ]; then
    mkdir "$VTOP"/src/"$arg"
    touch "$VTOP"/src/"$arg"/state

    echo "file=$arg" >> "$VTOP"/src/"$arg"/state
    echo "locker=$locker" >> "$VTOP"/src/"$arg"/state
    echo "date=$(date -r $arg +%s)" >> "$VTOP"/src/"$arg"/state
    echo "version=0" >> "$VTOP"/src/"$arg"/state
  fi

  source "$VTOP/src/$arg/state"

  if [[ -n $locker && $locker!=$user ]]; then
    echo "Cannot check in $arg: File locked"
    continue
  fi
  
  timestamp=$(date -r $arg +%s)

  if [[ $timestamp < $date ]]; then
    echo "Cannot check in $arg: File older than current head"
    continue
  fi

  ((version++))
  mv $arg "$VTOP/src/$arg/$version"
  chmod a-w "$VTOP/src/$arg/$version"

  echo file=$arg > "$VTOP/src/$arg/state"
  echo locker=$locker >> "$VTOP/src/$arg/state"
  echo date=$timestamp >> $VTOP/src/$arg/state""
  echo version=$version >> "$VTOP/src/$arg/state"
  
done
