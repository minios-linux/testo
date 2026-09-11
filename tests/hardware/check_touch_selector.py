#!/usr/bin/env python3
import json
state = json.load(open('/tmp/testo-touch-state.json'))
print(json.dumps(state, indent=2))
types = [event['type'] for event in state['events']]
assert types.count('begin') >= 2, state
assert types.count('update') >= 10, state
assert types.count('end') >= 2, state
assert not state['active'], state
