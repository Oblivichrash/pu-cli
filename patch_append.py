import re
import sys


def patch(path, pairs):
    s = open(path).read()
    for old, new in pairs:
        assert s.count(old) >= 1, (path, old[:70])
        s = s.replace(old, new)
    open(path, 'w').write(s)
    print('patched', path)


# the test-side append: a role and its words, shaped the way a turn stores them
patch('tests/mocks/test_helpers.hpp', [
    ('''#include "pu/core/logging.hpp"
#include "pu/model/endpoint.hpp"''',
     '''#include "pu/core/logging.hpp"
#include "pu/model/endpoint.hpp"
#include "pu/session/session.hpp"'''),
])

# rewrite the 71 call sites to the free helper
receiver = r'(session->Messages\(\)|session\.Messages\(\)|ws|conversation|edited|fresh|ctx)'
total = 0
for path in ['tests/unit/test_conversation.cpp', 'tests/unit/test_rewind.cpp',
             'tests/unit/test_serve_api.cpp', 'tests/unit/test_session_schema.cpp',
             'tests/unit/test_usage_ledger.cpp']:
    s = open(path).read()
    s2, n = re.subn(receiver + r'\.Append\((")', r'Append(\1, ("', s)
    open(path, 'w').write(s2)
    total += n
    print('rewrote', n, 'sites in', path)
print('total sites:', total)
assert total == 71, total
