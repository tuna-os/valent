# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: Tuna OS contributors

python3 = find_program('python3', required: false)
if python3.found()
  test('test-valent-nautilus', python3,
          args: [files('test-valent-nautilus.py')],
         suite: ['nautilus'],
  )
endif
