
if [[ ! -v VTOP ]]; then
  echo "Error: VTOP ENV variable not set"
  exit 1
fi

if ! mkdir $VTOP; then
  exit 1
fi

if ! mkdir $VTOP/etc; then
  exit 1
fi

if ! mkdir $VTOP/src; then
  exit 1
fi

