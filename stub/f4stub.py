#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""f4stub: the host side of the Cortex-M flash stubs that share the protocol engine (stub/common): the STM32F4 stub
(stub/stm32f4, docs/spec/stub-stm32f4.md), the GD32F30x stub (stub/gd32f30x, docs/spec/stub-gd32f30x.md) and the
AT32F43x stub (stub/at32f43x, docs/spec/stub-at32f43x.md).

A stub (built with `make -C stub/<target>`) is loaded by a running RadioFoundry built with CONFIG_STUB_ENTRY=y
through the debug link's STUB command, over the radio's USB serial port. It then answers on the same port (or, if it
had to enumerate again, on a port with the same serial number). stubtool.py hands the radios in BOARDS to it:

    stubtool.py PORT --rfoundry-enter --write-app build/dm1701/rfoundry_dm1701.bin   install a build
    stubtool.py PORT --rfoundry-enter --write-app build/dm1701/rfoundry_dm1701_codec.bin   a build merged with the codec
    stubtool.py PORT --rfoundry-enter --progmem flash.bin                      back up the whole internal flash (1 MB)
    stubtool.py PORT --rfoundry-enter --verify-progmem flash.bin               compare by CRC
    stubtool.py PORT --rfoundry-enter --q128 spi.bin                           back up the external SPI flash (16 MB)
    stubtool.py PORT --rfoundry-enter --write-q128 spi.bin                     put it back (changed 4 KB sectors only)
    stubtool.py PORT --rfoundry-enter --secreg secreg.bin                      back up the SPI flash's security registers
    stubtool.py PORT --attach --board md380 --write-secreg secreg.bin --confirm-secreg   put them back (changed registers only)
    stubtool.py PORT --attach --board md380 --boot reset                  restart into the firmware
    f4stub.py --self-test                                                 against a simulated radio, no hardware
    f4stub.py --embed build/stub-stm32f4/f4stub.bin                       put a new stub build into this file
    f4stub.py --embed build/stub-gd32f30x/gd32stub.bin                    (each target's image has its own place)
    f4stub.py --embed build/stub-at32f43x/at32stub.bin
    f4stub.py --check-embedded build/stub-stm32f4/f4stub.bin              exit 1 when the build differs from it

The tool sends the stubs embedded below (checked by their SHA-256), so the host tools and the web flasher send the same
bytes; `--rfoundry-stub FILE` sends another build instead. After a change to a stub, rebuild and run --embed; CI fails
while an embedded copy and a fresh build differ.

Framing and the debug link loader are stubtool.Radio's; what differs is here: the ops (ERASE / PROGRAM / RESET are
new, SUMS and READ take a flash address), 4 KB blocks inside the target's erase sectors, the interlock on the sector
that holds the application base and the update order that goes with it, and the bytes a sector shares with other data,
which are read back and kept (no radio has such a sector since the codec moved).

The target (TARGETS) is a property of the image and of the chip, never of a radio: an image says which it is by its
header's magic, a running stub by HELLO's name, and a board by its platform's stub (platform.toml stubs). One image
per target serves every radio on it. The board facts (bootloader end; on the STM32F4 the SPI flash wiring and the
crystal) come from the board registry (board.toml [flash.stub], pins.h, board.mk; tools/boards.py) into BOARDS below
and go to the stub as a CONFIG record (config_record) right after HELLO; the stub writes nothing until it has one, and
the tool checks its echo in the next HELLO. The board comes from the running RadioFoundry's VERSION reply, or from
--board.
"""
import argparse
import base64
import hashlib
import os
import struct
import subprocess
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import stubtool  # noqa: E402  (the shared framing, LZ4 decoder and debug link loader)
from stubtool import rfoundryboards  # noqa: E402  (the board registry, tools/rfoundry/rfoundry/registry.json)
from stubtool import protect  # noqa: E402  (protected flash regions, board.toml [[flash.protect]])

# --- F4STUB begin (f4stub.py --embed rewrites everything up to the end marker)
F4STUB_SHA256 = "5c74326ce13dd36a5a2c6a72bd89cb832829daeb6805a5bf9329bc6bc7543c18"
F4STUB_B64 = (
    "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"
)
# --- F4STUB end
# --- GDSTUB begin (f4stub.py --embed rewrites everything up to the end marker)
GDSTUB_SHA256 = "2b6761e636ec66ac9cfc9b915a636071ba65e9f10aab6f5a24752cdbcb6f3171"
GDSTUB_B64 = (
    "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"
    "IHSG/oe7HKH/BeQnQQc="
)
# --- GDSTUB end
# --- ATSTUB begin (f4stub.py --embed rewrites everything up to the end marker)
ATSTUB_SHA256 = "0bd61868358e7f5b7735d72cf63e2d416e2ae6302082b4a08988097aeb4230fc"
ATSTUB_B64 = (
    "eNqFOX1clFXW9z7PfIMwgBkOqA8zmANDOjBaoBXDAzx8DIWJFVltgG49+Enimmu+MSSaVruLWSqyFbtaayUoKiYqDYnuWu2+OwNqYB+y"
    "fTDm9DEjM8xNZJ733AHffd8/3t+Lv/ucc8/9Oufcc8/HiG1vCMh7z4fIjjgEfzmLywox0iIMeLhlavJ28MhVUxBD8AJEcHbQzdiKR97T"
    "6ypqCpADmZE1ItzXdugqNMUa20LxUTFOfE18sCIiL0HnFI+O+n2qPNlojMVZEVeh7Rpfsz8BztOiwcwOmSAFv5Lk8P1csia08Df6Mru0"
    "gk74yI1EdLKmQJWq7YhyqTaUtxdvwKlq17YNmZ1/35DcqZomBX+S4iu0AuzJ3XRrOyJKunMpt9jVnavtovyWW5E3ml1MDObN17RxrDca"
    "LSYcsl+L03rcyCHqEHfn994cZGgkkXa5kChMF/bk3zbwrog9PRjp24lsUDm4RnQR1O1IOJ2v7n8qD2fsypd5GDTcjy0ywe3mhK6r3vqa"
    "DlZUPIf0u3j1wBZR7jkje4hkLNy/7RWeHZCPYku8UNOlTpCPyiw44we3uUP+HDK8weN+xCkHG0SZp4d5ddtLPDOwmFiQuWu7Dlt+dlPO"
    "FEI06KVVQsl2IS+fcZV6JfOkwSTBDNRz0gle3X+vbrx3UdrCM73j3OC5V90RtpqORFHm0yro6CuSqpOrrunKmz4++y9SkiAPY52SMe86"
    "6MKZhri7OxQ2WGPAwswVnDjJwzIHCvAe9rC5a3wc6aNs5mOThZf4WFdkEQ7Yy5iZ5esXnizfzHKJz5Y/O219hKgs+mJ5vKjIMAjm0/EF"
    "cQQ/iTPS8r5z/3gP4ugeVwGipAE3NioLazpkIifKXMkr9wPfNdaKguQVLQWYq5k4j7XpxLJVEe1aMb6A2hql3W7DxpqOKYJM0ImThFiX"
    "dqXYzgasZc2ryto/Go5AmZ1NvKz/Md1RjyLb6AjvBbYRW/2yrmc4gn2scwev7pOCNaAteb814TDMSnPgZJQs82J0dUIP3o6I+5FBiH+Z"
    "R33erjnimXiUfIRXO+PbZ92Q3XwBrEE1l0tjfJgZdsksYElatBAFWjhs9nYgFiVjDxP5Gq/tRYaoqdME5eAUgp97y6qycKb8a0o5dj6V"
    "H3DJK2Rzf3B7uwjY/yRhCtzE4yGlYBBNvMwlBR8OdScc5oMDpKsm/D4eCJV6W/IVgqnawMucUlAI2RM0xuBATRfQc0v9DVW6So676qY9"
    "eXEP0Zr6CDLxXhnfA5DqzopUFXQU6Cm8H8UCPSU8ZxyHOWBvBXYhUsg5in3ZbLMaZgt513py/0q0WZcIysr1ygBHWWjm2/z03qcTrHOM"
    "DussKYhCSh+rqRcukfis5iNHPXuj1X0qjxzPFxAnBWsl67whNzZ85paCnrEWjxplGL8fACt9ESWphLPuWFtcoU5EqR86dCLvbeR1FTpR"
    "70cAgTs9Sj3hoJANoGdOO+g48KrXiJyFztnMayoGXTIb0uvWLVlXU8Cp0UI7NOpbqDQgQV7j4V9XX5OlXiz128uWVkrBv0kXCMo0+ENL"
    "zwIEfEGuF1F8gRR8VNJyHMzJl0pHpNqzRJUFbcFZYgRoBFgIsBCgCFCE+YXS+zLtxfEbQIuWVFLdrhnWMOO6lRl5v31tD8A5ctmtWVVL"
    "KveXaGfS3pLqSwr+Yvxy8FCK7mHN1O7hXOvm6TLTXf1XrsZ5p+FN+DY0D8lRkaBKMTpUSbsLpeCRUKdPFT1z4F2fClPtvheaMfgaibW7"
    "N73z0jEypTHpZSk4FlJ5K1ik50x/Xn+nK2lOslPWz81RgdVIIdWgPhvP+aVfClolZhAb9q3/uhLf+4ErzN2IBNyqTD3ECE2VAjDlt8Ux"
    "m1CK1ftAvfYwvTNlyvpCo0OZJAWvhr52I9MFV8Sc3n68r4zM8iLHfygQ9wY0j/zfMAhQrRzHmwD+Bdo/oQWhH++dER3pwAZkaCCcmUkp"
    "9SK2gSSZjQ4m6YnCv7tV3hmqEz4m+i8uNPttl9objW3TGVNL/1SvPRr7uNpJzkLLY5idoxMZF7VjdlDvrV/Ee+2LdBW/c5dPjPmct6g4"
    "RVdR73pqXR19J3wv3P9Tw5q4MwDXuy0abJK5YlOsIF9s0u/dDPRsKfdBz5b0ops11fmfPDTFKymiXDJ9A8QTNfCs5xpIsrmBzOTqefA1"
    "gqVwrZudPdUpm509Ungo3cZ6tioukZYKNDvbbz2EDKbiPwrBx8sTo9s5k8plRSzdA9HdvnI/tdrj3l3zAmG7WYHJ8LgNm6hOMNw8Ttrg"
    "xrOjwnc0Dd42l5IIX2v4y5mQYem6O9ZNgde1JBTnRoZv3KtPXSFpLZdJYs3ffFbV+Xyj47yg8YkoMy8HPMmOsYK8dz0qTH3/y2OfwKzQ"
    "EH0vx6E1QzsL7QDExZPQ/go4jZFWe2G8yv5KvNWuisezTa4HBOtsePt3pAsi7CKOvetRhK1x6ZjJdoUc7F4ubOWz/X1tfeSAto8crPk4"
    "oT1gf9Lh/yRMiQVvCJ4aY3MkwTWUgtN74Putu0h4bWhXp+6Bo88vbR+uVpjkA1MLlXqFT8RS8NQoMhxdLwW/HYNoNrZ/CM9mHNHw8pes"
    "e3PoQbDROn9bWy/s0ksOojX+TcuS8tS67JS6kX1t6qIeYk7oI1xCjleWAzpLwIaydbuGkIPK/Y/EcbnBPyLSoQB59oxq7lcK1HdcIFwW"
    "MuHPMScblIKXxkybIjoRR7qk4NZR6p9/Ggi66R6qjvMg/aA0Gb67RzW2PnLYHNGuLtZVOIZL/0Cbskhp+0Rk/INVcbmfhqnIMRZeW1Yq"
    "LEY/okEZuiG/83uSCyf7N9ZEAR8nJJkQ34mSaUwnm6n/F/zIcI6Ysy4CX9QbnwMIL3lU4WPVduEiyQz736ZoeV+GkCVg4ObYzStgGXNG"
    "WzwqdDiwse6HgUvuaFvCppqOKGGy8H5nTVdlghVszJpUM1UKOiRkDDit8w7yw/0ozeuc7M3GP7poZFYJh91oJs0TKM/RxVobMsY74oQE"
    "MUEx+eIkW1RRVPHC9h6SlwgtTWmLF+1eO+oe7tbWFIAHBKosjbUNu5Fx1Pmze+E9jFULDZkZqwE/nf/+9p//8e842H9jkm2yF0crhcgS"
    "lSMRYuLnSsUFgxjnnUy9BUdvIKpdCkaBJZy50Z1wgP9xAHF+4C0S9iyBRjOnVPCWc0dlAgrYHznN4z7MxQwiw9flOOM+iNlHA2gNcckC"
    "aJnXnWTDM6eLU7xYwTgRR/OnuZDbGun7COtDZ2P0P7ZfIcvsPWRhWg9ZXMIbzhNkpreI9XBbz9C5b0n2MBUZv3DuexRbBlyyu46HT/nU"
    "DfE47QoxwvrJJYNuNdhH5IO3tR/kP+pFMxW2brcINlgyoY9buqF6jgzLQnIT6YpwLtgoTG5v4VW9KDneNk28zYvl8jDPZPNtNpwccFPO"
    "OeBmNnB+3Rljiy1GaZGOHUKTgA0fA3f5+cgZ32kP49+4HyEzzQK0sD3qNUl05QIJz/NM3PMtfd7iiYDV3C5ME4bbY8IcXWj/Ex/fu2I6"
    "9mxm9/Fxfct0+1V6sDzqW/ZJ1va3+QhnaoLS04AVngYkBZskBFkW6UoTPG7MEfd4nLYXNtH6IfmNw4kVe2x7StDMfXy3V1cf62VZq3dq"
    "/eslf4b+7fWv2fby2xxIv/P+c+Qw92pxL7lpzvXaa88AbKSeoIJmEJjRVaAUOKcebqa2fXTY95Lt3YqjZNAMbyNgX4OuB+1WL7FvKd5a"
    "dI5EJtmTPyLaEk37R2RhyQvFm0s2l14h2jNThKQNSk9MDJOxgxzTMoRJnExwAoYIlJW3LH+chhN/cDUzRwObZhgdpf5NcefIefN62zny"
    "d7PKco70m1nDFvKFeS1QBuG7Fk77lsKSc+SE9hy5asZJNbYt5DTgP5gh8lWuhple87nvzTkrAZOlW6/jHKRfbnubOLWrn6qG9Qe5vyq3"
    "EGPSOXIBVqnSz5EDnNV3yT6R1xlj/aE1yPufdvB1KTEyq+9jipliATsLmDUrATCHvbykvBRi/YY7hIchu0GmmMsGkeZAhgq53ppE767j"
    "BqXYcymFCVMO3uDmnuYh+7N/A9npuRvjJ3Km3ujl67A+dd14ttNSRbMdKXj6xuvkK7gbzG4BeJ8t93oFg5LwfBZ0OOqab5tfklgBnpzs"
    "9x1jM0vYnQphf8D+kBScORr5PrNTJ8wtQga8k22G2IAgfpj38FZvUj1uRiar11IPORyxJ5w3Dg0srU5oTy3uW44tfVUQByvn/yuXyB67"
    "MoT0PwzphGtDpf4bD0pDpV6mSuVGeoX7Vt1pfgJqEKh3JUnJhetQ8L+0FkVBaQZCKhV9h8fgTV6FPo1/foBmmDesRtxuhLiFgF/UII4v"
    "W5xzZyTi8oG+D+jzULimVSHIQSug0VqiHPZx3jMeZ5yPI64NXo7ZSO0UopKxj7TQLHFRD8AJnP83jiboeTCf4nkUz3wLdpAlf6a8/ULO"
    "SBpkbJHJICeMapNzRhZDf3IyHee9DJwgm8BxGN9R/Gph2XKDv86Q6081lFXFiQZvTW2ul6uNq9gGu8410qgHmRLMngtnzYX8WJaJ7sj1"
    "MuxZwDR6sNOcd+Du9v9iqKb3a6ikUab1l/GRjeBzd/9C19xa8aztm4qpMCOS7FuR65fF7VvKGiDXXk1zb7thaRUbsMftq1ptg7np9KtK"
    "l4K7fhnPwl/4ZTwL14pnyWRoieL/l5FDdWxZWrmMe6dy9rrV60JBl0R5MUzwcnKIbcZ7qD3RShCbP30c3vACoDVSGrsHW7oB4mYr5Hof"
    "tSGDbGdV9XudTHPCBsYU4yyYsDNZM9T9O5lm2V5sYXbi5p28xxUKPi8phDeHyhKZpqWVqXnqDTHPyE3fDyzfyKamOOcXYX0MwdGMkXHi"
    "jL08cc0rrI+v5xWCur9Zdz7ekrcNakstwavgfawi7jmFQqIlr4lXupZWpxY16z5ZvrQSZ3xSddENu6xABK/xujuIorHpRtPI8SM511XM"
    "Ll4+EAVaLiP0FbS6j0zby7/XjwzTCnVC05Hf86p+Sjdt3AnnaGBeNml2w3kzNHm9R7DlR7e29HUit58C+U5VScE8csCnZVkTM3DCNyVa"
    "59pN0s2nOmM4yPfhXaAabEUI4gFCC62TkbURWZETjJ7a9gWw9z5oA9BUPskyxYSuf/QCrWZuR73IwYz/02IH8wc8jl9m6ReugTnN/Mxs"
    "RSVsCfssOvLA0UJkeJGYzRZRoX9UDAVPhzLEuI0029ZCzjzTrILvHeay6iZNc2QDmQU5uFH7KkkBmGJ+laRqKc8513piGgBn259b1UBm"
    "m6dGNRCTdirMT9NO1TSQO7VxK9n2U6uaipoKG0iGWQfjczgdjJs5HYync6w+FKwLwV7cq+27icW8m2RAxn+X+fdFf4AVd3OhYE3oNXK3"
    "Vpcup7jkHYJR7mc37f1O6gzY6xSu9zf+anotX5tDpRkcQoYbbpRkL36RpGsjDSB22COunT4j9UXgwNr/3kaUeq8zVYxdhVKznOp3I/Xb"
    "BDwfg4JGXUaxtshJFjYiMVfIEM4XFB69SFDLlyS5UePTQpUYCg6F8PTpX9JeKHg8VJ8f77oMNURT/uS+PVeVSOlbzG4GWFX0q8IMmB0b"
    "wqDjjArgxSznhoc6A91rsHMS99PQT9vXnzx+pHZ6M1iXktnJ+/sfKgwFM0NzxAXVe/h6ge0LBf8J+ysGdoPekeFlPqovmusdotX9Vphd"
    "JHxGzHa+OFO0CN0F6cIa98bljKcHLSIWbke+oo8Xd+Sz/X/2qMFyrw5gy1duevbTzs7A4JoPXaZN2HSq/6ft8p2Ui+OB++uO9aPZR5xz"
    "gYeRsQwBC3ZBvicUvBFSNCLjO06VR2G5Qv7YqNxJNYBmfUniW04JKcXyPVDzL1V5InAoeD6EjMi7vl4eQGWzLEh/0oeiI51xBB96zych"
    "pw9p6K85xR6kOQI5ws+uTGFqEayuCgUvjEUE7CtOQf2iFC642KjtkDmxkdsJNrOa7YQxK5u3ExapAvby3PztRNai9snVJ10Kz1bsh9tu"
    "dtMY8BP4/zSIOey90ACqACYDvAxjpARxVPrysPR1/uxDczbhOdkjCw69TqLsJ4DPbP+8Q38C2TeM8YICpM+Eu9sE8mT7Uw4pPKrMUHBF"
    "aG8x/X0jPTy2KCwrAlnry2QgK84AmZ4EWd8yOjt9UvSIE3y1+ndUvkUILHXpGBu171k20nrym2e5hk44McEFYw9GaGhlqkxHBjmnCNgf"
    "hlq1kb7AUHB07HB+j+u336FZB93v+iTs8iF1kQerL0BdzahR0r/ctTOwKXtkoK0z0LIm3rFme21hpOPQxrqT5rx4h+MI2N7YbHFY3MPX"
    "+b9pU4TtdcHYCb5upLstSxjvPzwmD1jL+sjixsJ8ye9sK5qgr4N5cmchyHlgDJvr/D1toaBnzCRmCUtWxIuNBciocliFeIece+k7+j72"
    "kmlm3bRdvOR/tU123/HR4evsaGwVSq3zv9R2HPSSPbK1rQi0+/HNw+NjrF1AEAGea7tMtJB5SP71cEL5mD0/e+SZttJru9S0lrrDyyqg"
    "xh0R2z4jiw/3A4d1bY8K4y/PMIYFeeM4PnxT3qScoMvGhDxl3ge8vLccuC8Kc7+s7Qo51lIgRA/Sm8sO05a0vRdADy4UZHpdFtBuyu7W"
    "+GSaD/gfIc6sHzOKScUvrkCiTcgRThRUtE8vPZyf7Z/RZoX1M8YeIbLsPbzKJ1MNO7Wc+juTuGSlpjOCk33XCbVInV/bFgeylt38PKz7"
    "mW0R0Cu5ifXUrrSww8IxaldjraFgDug0XViy8pZOtdxiN7XXANjypQm79UP7CnDQs72fFJqR6WNn7Yy9R46Eq/3Lrf3E2tgZtuALrSfB"
    "o2X7na3r4MS4m428Usge+bhVdl+sbhfo8Wwrm5cQcdSjza7zf9iKhZXF/QQhC3g5ZNzrrC5GhliIVxJU+Z+2YsubfLA/FPTeNIrLip2k"
    "0I7Az2SBp0HGBqdRfAJo1v9By/ZvPPSYjQ2gRa7n4RXM2QGSP3MI3xdwbf6ORjjrdXlcvAMb3gS6vfWAbwpTxrdtLMvp8bHMsG4vWMBv"
    "WkHCxgFS0nIyLM2q1gFiBWmz/WLrqVUULmvdTR43/0x/JWqleypd2SDnW6MDJNJMNV3Tigz3FA+ATFMFZ5gn8yE6L81VO1016y3rvroZ"
    "1jr/E6D3LSBVhs1JSkCC+UL6hARTDxnFWcXj1AX/TY06lEzffS0D9rLteaqhbXAWewgvCLhu+26ondrK31YiERnSwVboikBbIn33a+m7"
    "f3qUjfoG3j39nYnV0N/d6K9RoI2Y3d/ipNe/hfgFFhPXqgJJ5o+axHGbiWil0W36TZN4OfzepOD6U7f8WHDCHr6E9vmE37sCcPie8f9b"
    "Wqb9YNp5bvWCg+aBOxpzvljvf3DFivLKI/ff84x8Ibf5xI95O6O9V/dduvTK0cpPD59Z1nyht2/rhq81LYnXu7piMYIMAVs/nvEaQnWY"
    "YbGasSEGo+4MVQRiGAYhtQwhDIhMnow4LE/GCMuSGUaerEBYKX+BVSGtWgbbaIAVpRxDLgOgnoKJv0cgr1+WMM7rJlonpGdY5s676+7M"
    "rBw+Ny9fCE+CxMfLIjQINQGtC1C3NMPaTesGuo7hchaXLX6IR4sql1WvEdb8ZvWytb/9Xx3uqZWVtSJXu+43Vf8Xnav99drqypUInaH/"
    "AadC6L8AalbXxA=="
)
# --- ATSTUB end

MAGIC = 0x46345342                     # 'F4SB': the STM32F4 stub's ERASE and RESET (stub/stm32f4/f4stub.h)
OP_HELLO, OP_PEEK, OP_SUMS, OP_READ, OP_RESET, OP_ERASE, OP_PROGRAM = 0x01, 0x02, 0x07, 0x09, 0x0D, 0x10, 0x11
OP_XERASE, OP_XPROGRAM, OP_CONFIG = 0x12, 0x13, 0x14
OP_SREAD, OP_SWRITE = 0x15, 0x16       # the SPI flash's security registers (stub version 5)
OP_ESCAPE = 0x17                       # replies with 0xFE / 0xFF as FE 00 / FE 01 (version 7; the web page on macOS,
                                       # whose tty drops 0xFF bytes; pyserial does not, so this tool sends it never)
MEM_INTERNAL, MEM_SPI = 0, 1           # the memory byte SUMS and READ end with (stub version 2)
OK, BADSUM, BADOP, BADARG, TOOLONG, REFUSED, FLASHERR, NOCONFIG = 0x05, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x10, 0x11
VERSION = 8                            # the embedded stub's protocol: 3 added the image header and the IWDG feed,
                                       # 4 CONFIG and HELLO's record echo, 5 SREAD and SWRITE, 6 a 10 s IN wait
                                       # (the same ops: a host takes 5 and 6 alike), 7 ESCAPE, 8 opt-in 1 MiB flash proof
CONFIG_VERSION = 4                     # the first protocol with CONFIG
SREG_VERSION = 5                       # the first protocol with the security registers
SREG_LEN, SREG_COUNT = 256, 3          # registers 1-3 at 0x001000, 0x002000, 0x003000 (stub/common/stubeng.h)
SREG_MFR = 0xEF                        # the JEDEC manufacturer the stub sends their commands to (Winbond)
SR2_LB1 = 0x08                         # status register 2: LB1; LB2 and LB3 are the next bits up (one-time locks)
SREG_TIMEOUT = 3.0                     # an erase (400 ms worst case) and a page program
HELLO_CONFIGURED = 0x80                # HELLO flags: a board record is in force
HELLO_LEN = 26                         # HELLO v4 without the record echo
REC_LEN, REC_LAYOUT = 24, 1            # the board record (stub/stm32f4/f4stub.h)
BLOCK = 4096
FLASH_BASE = 0x08000000
APP_BASE = 0x0800C000                  # sector 3: the bootloader starts the application here; 0-2 are never written
SUM_MAX = 800                          # SUMS records per request (the stub allows 820)
READ_PACK = 16                         # blocks per READ request
ERASE_TIMEOUT = 6.0                    # 128 KB: 2 s worst case in the data sheet, the stub gives up at 4 s
RUN_ADDR = 0x20000000                  # the stub's link address, which RadioFoundry reports as STUB INFO's load_addr
DESC_LEN = 0x80                        # the codec descriptor at the end of the codec flash (platform/stm32f4/codec_desc.h)
DESC_MAGIC = 0x43534544                # "DESC"
SRAM_SIZE = 128 * 1024                 # stub/stm32f4/f4stub.ld: .bss and the stack use all of it after the jump



def f405_sectors(flash_kb=1024):
    """[(index, addr, size)] of a single-bank STM32F4: 4 x 16 KB, 64 KB, then 128 KB each."""
    out = []
    addr = FLASH_BASE
    i = 0
    while addr < FLASH_BASE + flash_kb * 1024 and i < 12:
        size = 0x4000 if i < 4 else (0x10000 if i == 4 else 0x20000)
        out.append((i, addr, size))
        addr += size
        i += 1
    return out


GD32_SECTOR, GD32_SECTORS = 0x1000, 768  # stub/gd32f30x/gd32stub.h: 4 KB logical sectors, up to 3 MB


def gd32_sectors(flash_kb=1024):
    """[(index, addr, size)] the GD32F30x stub's engine sees: 4 KB sectors over the flash it reports (a stub before
    the two-byte ERASE reports 1 MB at most; docs/spec/stub-gd32f30x.md 2)."""
    n = min(flash_kb * 1024 // GD32_SECTOR, GD32_SECTORS)
    return [(i, FLASH_BASE + i * GD32_SECTOR, GD32_SECTOR) for i in range(n)]


AT32_SECTOR, AT32_SECTORS = 0x1000, 1008  # stub/at32f43x/at32stub.h: 4 KB logical sectors, up to 4032 KB


def at32_sectors(flash_kb=1024):
    """[(index, addr, size)] the AT32F43x stub's engine sees: 4 KB sectors over the flash it reports (a stub before
    the two-byte ERASE reports 1 MB at most); the stub erases the 2 KB or 4 KB physical sectors each holds
    (docs/spec/stub-at32f43x.md 2)."""
    n = min(flash_kb * 1024 // AT32_SECTOR, AT32_SECTORS)
    return [(i, FLASH_BASE + i * AT32_SECTOR, AT32_SECTOR) for i in range(n)]


class Target:
    """A stub target: its image (embedded in this file as <var>_B64), the header that names it, its HELLO name and op
    magic, the protocol versions, the flash map its engine sees, the board record CONFIG takes, and where RadioFoundry
    runs the image (run, the link address; ram, what the stub may use from there, its stack top included)."""

    def __init__(self, key, label, hello, magic, hdr_magic, hdr_min_version, version, config_version, rec_len, run, ram,
                 sectors, var, watchdog):
        self.key, self.label, self.hello, self.magic = key, label, hello, magic
        self.hdr_magic, self.hdr_min_version, self.version, self.config_version = (hdr_magic, hdr_min_version, version,
                                                                                    config_version)
        self.rec_len, self.run, self.ram, self.sectors, self.var, self.watchdog = (rec_len, run, ram, sectors, var,
                                                                                    watchdog)

    @property
    def stub_dir(self):
        return "stub/" + self.key


# The targets, by their directory under stub/ (a platform.toml stubs entry names it). The STM32F4 header's version and
# feed flag: a watchdog build of RadioFoundry enters only an image of version 3 or later with the flag; the GD32F30x
# and AT32F43x headers exist from their first version (stub/*/..._header.h)
TARGETS = {
    "stm32f4": Target("stm32f4", "STM32F4", b"F4STUB", MAGIC, 0x48533446, 3, VERSION, CONFIG_VERSION, REC_LEN, RUN_ADDR,
                      SRAM_SIZE, f405_sectors, "F4STUB", "IWDG"),
    "gd32f30x": Target("gd32f30x", "GD32F30x", b"GDSTUB", 0x47445342, 0x48534447, 1, 1, 1, 8, 0x20000000, 32 * 1024,
                       gd32_sectors, "GDSTUB", "FWDGT"),
    "at32f43x": Target("at32f43x", "AT32F43x", b"ATSTUB", 0x41545342, 0x48535441, 1, 1, 1, 8, 0x20000000, 32 * 1024,
                       at32_sectors, "ATSTUB", "WDT"),
}


def board_target(b):
    """The target of a registry board: the one its platform builds (platform.toml stubs), None if none."""
    return next((k for k, t in TARGETS.items() if t.stub_dir in b.platform_stubs), None)


# Flash the firmware owns on each radio: the application region of its linker script (the board registry,
# tools/boards.py). Everything else in a sector that is rewritten is read back from the radio and written again
# unchanged (no radio shares a sector with the codec any more, since it moved; the rule stays for one that does).
# Sectors with no owned byte are never erased, except "codec": the flash from the application's end to the end of
# flash, the codec's own sectors (or slot), written only from an image merged with it (docs/spec/codec-placement.md),
# which carries all of them; None on a radio whose image runs to the end of flash (no codec in flash). The radios:
# every board whose platform's stub takes this tool's profiles.
#
# The rest of a profile is the stub's board record (record()), from the registry's [flash.stub] (tools/boards.py
# Board.stub): "id" (echoed by HELLO), the bootloader's end ("boot_end", where the image starts), the target, and on the
# STM32F4 the crystal ("hse") and the SPI flash ("spi"): SPI block, mode, the fastest clock, SCK / MISO / MOSI and their
# alternate function, the chip select, and other chip selects on that bus to hold high ("idle").
BOARDS = {b.id: {"name": b.name, "names": tuple(b.debuglink_names), "owned": [b.app_region],
                 "codec": (b.app_region[1], b.flash_end) if b.app_region[1] < b.flash_end else None, "id": b.stub["id"], "target": board_target(b),
                 "hse": b.stub.get("hse"), "boot_end": b.stub["boot_end"], "spi": b.stub.get("spi"),
                 "spi_nand": b.stub.get("spi_nand"),
                 "protect": b.protect}
          for b in rfoundryboards.BOARDS.values() if b.stub and b.stub["tool"] == "f4stub"}


def sector_of(sectors, addr):
    """The (index, addr, size) of the sector starting at addr, or None"""
    return next((s for s in sectors if s[1] == addr), None)


# Every profile's image starts on a sector of its target's map above the first (the engine refuses anything else)
for _bid, _b in BOARDS.items():
    if _b["target"] not in TARGETS:
        raise ImportError("f4stub: the %s's platform builds none of the stubs this tool drives (%s)"
                          % (_bid, ", ".join(t.stub_dir for t in TARGETS.values())))
    _s = sector_of(TARGETS[_b["target"]].sectors(1024), _b["boot_end"])
    if _s is None or _s[0] == 0:
        raise ImportError("f4stub: the %s's image starts at 0x%08X, not on a sector of the %s stub's map above the first"
                          % (_bid, _b["boot_end"], TARGETS[_b["target"]].label))
# The wiring a stub before protocol 4 has built in, as the record after its board id byte: SPI1 mode 0 at 4.5 MHz,
# PB3-PB5 (AF5), chip select PD7, nothing held high, an 8 MHz crystal. Such a stub serves only a board whose record
# matches it
V2_WIRING = (bytes([REC_LAYOUT, 1, 0]) + (8000000).to_bytes(4, "big") + APP_BASE.to_bytes(4, "big")
             + (4500000).to_bytes(4, "big") + bytes([0x13, 0x14, 0x15, 5, 0x37, 0xFF, 0xFF, 0]))


def pin_byte(name):
    """'PB12' -> 0x1C (port << 4 | pin), None -> 0xFF"""
    if name is None:
        return 0xFF
    if len(name) < 3 or name[0] != "P" or not "A" <= name[1] <= "I" or not 0 <= int(name[2:]) <= 15:
        raise ValueError("pin %r" % name)
    return (ord(name[1]) - ord("A")) << 4 | int(name[2:])


def record(b):
    """The board record the stub's CONFIG takes, from a profile's fields (BOARDS): the GD32F30x and AT32F43x stubs' 8
    bytes (stub/gd32f30x/gd32stub.h, stub/at32f43x/at32stub.h: board id, layout, 0, the bootloader's end) or the
    STM32F4 stub's 24 (stub/stm32f4/f4stub.h)"""
    if b.get("target", "stm32f4") != "stm32f4":
        nand = b.get("spi_nand")
        rec = bytes([b["id"], 2 if nand else 1, 0, 0]) + b["boot_end"].to_bytes(4, "big")
        if nand:
            # Layout 2: the SPI NAND the stub reads as the external memory (stub/gd32f30x/gd32stub.h)
            rec += bytes([pin_byte(nand["cs"]), pin_byte(nand["clk"]), pin_byte(nand["io0"]), pin_byte(nand["io1"]),
                          1 if nand["dual"] else 0, 0]) + nand["mb"].to_bytes(2, "big")
        assert len(rec) == TARGETS[b["target"]].rec_len + (8 if nand else 0)
        return rec
    spi = b["spi"]
    if spi and len(spi["idle"]) > 2:
        raise ValueError("the board record holds at most two chip selects to keep high")
    idle = list(spi["idle"]) + [None] * (2 - len(spi["idle"])) if spi else [None, None]
    rec = bytes([b["id"], REC_LAYOUT, spi["bus"] if spi else 0, spi["mode"] if spi else 0])
    rec += b["hse"].to_bytes(4, "big") + b["boot_end"].to_bytes(4, "big") + (spi["hz"] if spi else 0).to_bytes(4, "big")
    rec += bytes([pin_byte(spi and spi["sck"]), pin_byte(spi and spi["miso"]), pin_byte(spi and spi["mosi"]),
                  spi["af"] if spi else 0, pin_byte(spi and spi["cs"]), pin_byte(idle[0]), pin_byte(idle[1]), 0])
    assert len(rec) == REC_LEN
    return rec


# A profile with the stub id the registry keeps for tests (0xFE, tools/boards.py STUB_TEST_ID), so HELLO never names a
# real board for it, for the tests here, in tests/host/f4stub_wire_check.py and in the web flasher's
# (site/tests/fixtures.py): the SPI flash on SPI2 in mode 3 with chip select PB12, a second chip select on that bus
# (PD14) held high, and application sectors 3-7 with the codec in 8-11
TEST_BOARD = "spi2test"


def test_board():
    return {"name": "SPI2 test board", "names": (), "owned": [(APP_BASE, 0x08080000)], "codec": (0x08080000, 0x08100000),
            "id": 0xFE, "target": "stm32f4", "hse": 8000000, "boot_end": APP_BASE,
            "spi": {"bus": 2, "mode": 3, "hz": 4500000, "sck": "PB13", "miso": "PB14", "mosi": "PB15", "af": 5,
                    "cs": "PB12", "idle": ["PD14"]}}


def config_record(board_id):
    """The board record of one of BOARDS"""
    return record(BOARDS[board_id])


def board_by_id(num, target=None):
    """The board whose stub id is num (among target's boards when given: ids are unique per tool, the check is cheap)"""
    return next((bid for bid, b in BOARDS.items() if b["id"] == num and target in (None, b["target"])), None)


class F4Error(stubtool.DumpError):
    pass


class CodecGuardError(F4Error):
    """guard_codec's refusal: raised before any erase, so the radio's flash is as it was."""


class UncommittedError(F4Error):
    """write_image stopped after it erased sector 3 (a lost link, a failed step, a verify): the application is not
    committed, so the radio starts in its bootloader (DFU) until an install finishes. The message says how to finish."""


def uncommitted_note(board_id, step, steps, cause):
    return ("the install stopped at step %d of %d (%s). The application is not committed: the radio starts in its "
            "bootloader (DFU, its screen dark) until an install finishes; the bootloader itself was not touched. "
            "Finish it: if the stub still runs, stubtool.py PORT --attach --board %s --write-app IMAGE --boot reset; "
            "else rfoundry flash IMAGE (no --route), which takes the bootloader route (with --stock FILE for the key and "
            "codec)"
            % (step, steps, cause, board_id))


def commit_note(board_id, cause):
    """The link went down once the commit word was sent: it may be in, so the radio may start either way"""
    return ("the install stopped while committing (%s): the commit word may already be written. If the radio starts "
            "RadioFoundry, the install finished. If it starts in its bootloader (DFU, its screen dark), finish it: if the "
            "stub still runs, stubtool.py PORT --attach --board %s --write-app IMAGE --boot reset; else rfoundry flash "
            "IMAGE (no --route), which takes the bootloader route (with --stock FILE for the key and codec)"
            % (cause, board_id))


def failure_cause(e, port):
    """What stopped an install, with the cable advice when a write stalled (stubtool main prints it only for an error
    that reaches it unwrapped)"""
    if type(e).__name__ == "SerialTimeoutException":
        return "%s: %s" % (e, stubtool.stalled_text(stubtool.unsent_bytes(port)))
    return e


STUB_USB_ID = (0x1FC9, 0x0094)	# RadioFoundry's and the stub's USB identity (same serial number too)
PORT_FALLBACK_S = 10.0		# how long the original port name gets before a look-alike is tried
PORT_WAIT_S = 20.0		# how long attach() waits in all for the stub's port after a fresh enumeration


class PortInfo:
    def __init__(self, device, vid=None, pid=None, serial=None, location=None):
        self.device, self.vid, self.pid, self.serial, self.location = device, vid, pid, serial, location


def usb_ports():
    """The serial ports pyserial can see, as PortInfo."""
    from serial.tools import list_ports
    return [PortInfo(p.device, p.vid, p.pid, p.serial_number, p.location) for p in list_ports.comports()]


def pick_port(ports, orig):
    """The port the stub came back on, when the one it left is gone or stale. ports: PortInfo list; orig: the PortInfo
    of the port RadioFoundry was on (None if it's unknown). The radio keeps its USB serial number, but a re-enumeration can give
    it the next ttyACM number while Linux still holds the old one, so the name is no proof. When the original's USB
    location is known (the physical port, what /dev/serial/by-path encodes) only a port there counts. Otherwise the
    same serial number if only one port has it, else the only port with the stub's USB ID. None when that is not
    unique: a second radio must not be picked up."""
    cands = [p for p in ports if (p.vid, p.pid) == STUB_USB_ID
             and not (orig and os.path.realpath(p.device) == os.path.realpath(orig.device))]
    if orig is not None and orig.location:
        # a known physical port is decisive: the same radio re-enumerates on the same one
        same = [p for p in cands if p.location == orig.location]
        return same[0] if len(same) == 1 else None
    if orig is not None and orig.serial:
        same = [p for p in cands if p.serial == orig.serial]
        if len(same) == 1:
            return same[0]
    return cands[0] if len(cands) == 1 else None


class PortFollower:
    """F4Radio's `reopen`: opens the stub's port again after a fresh enumeration. The original name first; once it
    has had PORT_FALLBACK_S, every other try goes to a look-alike (pick_port), so a radio that came back as ttyACM1 is
    found while a slow ttyACM0 still works."""

    def __init__(self, serial_mod, path, baud=115200, ports=usb_ports, clock=time.monotonic, log=print):
        self.serial, self.path, self.baud, self.ports, self.clock, self.log = serial_mod, path, baud, ports, clock, log
        self.tries = 0
        self.start = None
        self.said = None
        self.orig = None
        try:
            real = os.path.realpath(path)
            self.orig = next((p for p in ports() if os.path.realpath(p.device) == real), None)
        except (ImportError, OSError):
            pass

    def __call__(self):
        now = self.clock()
        if self.start is None:
            self.start = now
        self.tries += 1
        path = self.path
        if now - self.start >= PORT_FALLBACK_S and self.tries % 2 == 0:
            try:
                alt = pick_port(self.ports(), self.orig)
            except (ImportError, OSError):
                alt = None
            if alt is not None:
                if alt.device != self.path and self.said != alt.device:
                    self.said = alt.device
                    self.log("%s did not answer; trying %s (same USB device)" % (self.path, alt.device))
                path = alt.device
        return low_latency(self.serial.serial_for_url(path, self.baud, timeout=0.1))


def low_latency(port):
    """An FTDI cable holds received bytes for its latency timer, 16 ms by default; 1 ms halves every request's round
    trip. pyserial sets it on Linux only; elsewhere, and on URLs and fakes, nothing changes."""
    try:
        port.set_low_latency_mode(True)
    except (AttributeError, NotImplementedError, OSError, ValueError):
        pass
    return port


def board_for(name):
    for bid, b in BOARDS.items():
        if name == bid or name in b["names"]:
            return bid
    return None


def inside_git_tree(path):
    """True when path's directory is inside a git work tree: flash dumps hold the proprietary bootloader and the codec,
    and are never written there (docs/spec/debuglink.md 3.10)."""
    d = os.path.dirname(os.path.abspath(path)) or "."
    while not os.path.isdir(d):
        d = os.path.dirname(d)
    try:
        r = subprocess.run(["git", "-C", d, "rev-parse", "--is-inside-work-tree"], capture_output=True, text=True)
    except OSError:
        return False
    return r.returncode == 0 and r.stdout.strip() == "true"


def load_segments(path, board_id):
    """[(addr, bytes)] for a build: the application .bin at the board's application base, and for an image merged with
    the codec (rfoundry_<board>_codec.bin, which runs to the end of flash) the codec sectors as a second segment."""
    data = open(path, "rb").read()
    base = BOARDS[board_id]["boot_end"]
    codec = BOARDS[board_id]["codec"]
    if codec is None or base + len(data) <= codec[0]:
        return [(base, data)]
    if base + len(data) != codec[1]:
        raise F4Error("%s runs to 0x%08X: a build merged with the codec runs to 0x%08X, a plain build ends before "
                      "0x%08X" % (path, base + len(data), codec[1], codec[0]))
    cut = codec[0] - base
    return [(base, data[:cut].rstrip(b"\xff")), (codec[0], data[cut:])]


class F4Radio(stubtool.Radio):
    """A radio running one of the stubs in TARGETS. port: a pyserial-like object; reopen: a callable that opens the port
    again (after the stub enumerated afresh) and returns it, or None. target: the TARGETS key the stub to load is (set by
    run() before the hand-over, so a wrong image is refused before it is sent), then the one HELLO names."""

    def __init__(self, port, log=print, retries=3, reopen=None, target=None):
        super().__init__(port, log=log, retries=retries)
        self.reopen = reopen
        self.install_started = False    # write_image erased the commit sector: the application is uncommitted until it ends
        self.target = target
        self.flash_kb = 0
        self.rdp = 0
        self.adopted = False
        self.version = 0           # from HELLO
        self.board = None          # the BOARDS key the stub is configured for (version 4), or None
        self.record = b""          # the board record HELLO echoes

    def check_stub(self, image, load, size):
        check_stub_fits(image, load, size, self.target)

    @property
    def t(self):
        """The Target of the stub this radio runs (the STM32F4 one until a HELLO or the caller says otherwise)"""
        return TARGETS[self.target or "stm32f4"]

    def sectors(self):
        return self.t.sectors(self.flash_kb)

    # ---- talking to the stub
    def hello(self):
        r = self.request(OP_HELLO, retries=0, timeout=0.5)
        t = next((t for t in TARGETS.values() if r[:6] == t.hello), None)
        if t is None or len(r) < 17:
            raise F4Error("unexpected hello %r: not a stub this tool drives (%s)" % (
                r[:16], ", ".join(t.label for t in TARGETS.values())))
        if self.target is not None and t.key != self.target:
            raise F4Error("the %s stub answers, but this radio needs the %s stub" % (t.label, self.t.label))
        self.target = t.key
        self.version = r[6]
        self.max_payload = (r[7] << 8) | r[8]
        self.flash_kb = (r[9] << 8) | r[10]
        self.rdp = r[11]
        self.adopted = bool(r[12] & 1)
        self.app_base = int.from_bytes(r[13:17], "big")
        self.spi_size = int.from_bytes(r[17:21], "big") if len(r) >= 24 else 0
        self.spi_id = r[21:24].hex() if len(r) >= 24 else ""
        if self.version >= t.config_version:
            if len(r) < HELLO_LEN or len(r) != HELLO_LEN + r[25]:
                raise F4Error("HELLO v%d is %d bytes: malformed" % (self.version, len(r)))
            self.record = bytes(r[HELLO_LEN:])
            self.board = board_by_id(r[24], t.key) if r[12] & HELLO_CONFIGURED else None
        elif self.app_base != APP_BASE:
            raise F4Error("the stub reports the application at 0x%08X, this tool knows 0x%08X" % (self.app_base, APP_BASE))
        return self.version, self.max_payload

    def configure(self, board_id):
        """Send the board's record (CONFIG) and check the echo in the next HELLO; the stub writes nothing before. Also
        what stubtool.Radio.rfoundry_enter calls once the stub answers (board_id None there unless run() passed one). A stub
        already configured with exactly this record is left as it is. board_id None: keep what a configured stub has
        (an --attach without --board), else stay unconfigured (reads of the internal flash only). A stub before version
        4 (2, or 3 with only the image header) has no CONFIG: its wiring is built in (V2_WIRING), so it is refused for a
        radio whose record differs. A board of another target than the running stub's is refused."""
        if board_id is not None and board_id not in BOARDS:
            raise F4Error("%s is not a radio these stubs know (%s)" % (board_id, ", ".join(BOARDS)))
        if board_id is not None and BOARDS[board_id]["target"] != self.t.key:
            raise F4Error("the %s takes the %s stub, but the %s stub runs: nothing written" % (
                BOARDS[board_id]["name"], TARGETS[BOARDS[board_id]["target"]].label, self.t.label))
        if self.version < self.t.config_version:
            if board_id is not None and config_record(board_id)[1:] != V2_WIRING:
                raise F4Error("this stub (protocol %d) drives the SPI flash wiring built into it and can't serve "
                              "the %s: restart the radio and enter again" % (self.version, BOARDS[board_id]["name"]))
            self.board = board_id
            return
        if board_id is None:
            if self.board is not None:
                self.log("stub already configured for the %s" % BOARDS[self.board]["name"])
            return
        rec = config_record(board_id)
        if self.board == board_id and self.record == rec:
            return
        self.request(OP_CONFIG, rec, retries=0)
        self.hello()
        if self.board != board_id or self.record != rec or self.app_base != BOARDS[board_id]["boot_end"]:
            self.board = None
            raise F4Error("the stub did not take the %s's board record (HELLO echoes %s): nothing written"
                          % (BOARDS[board_id]["name"], self.record.hex() or "none"))
        self.log("stub configured for the %s: %s" % (BOARDS[board_id]["name"], "SPI flash %d KB (JEDEC %s)" % (
            self.spi_size // 1024, self.spi_id) if self.spi_size else "no SPI flash answered"))

    def need_board(self, board_id=None):
        """Writes need the stub configured, for board_id when given"""
        if self.board is None or (board_id is not None and self.board != board_id):
            raise F4Error("the stub is not configured for %s: nothing written" % (
                BOARDS[board_id]["name"] if board_id else "a radio (pass --board)"))

    def attach(self):
        """After ENTER: the stub either adopted RadioFoundry's USB device (same port, answers at once) or enumerated again (the
        port goes away and comes back with the same serial number)."""
        end = time.monotonic() + 2.0
        while time.monotonic() < end:
            try:
                self.drain(0.05)
                self.hello()
                break
            except (stubtool.DumpError, OSError):
                time.sleep(0.1)
        else:
            if self.reopen is None:
                raise F4Error("the stub does not answer on this port, and no way to open it again was given")
            self.log("waiting for the stub's USB port to come back")
            try:
                self.port.close()
            except OSError:
                pass
            end = time.monotonic() + PORT_WAIT_S
            while True:
                try:
                    self.port = self.reopen()
                    self.hello()
                    break
                except (stubtool.DumpError, OSError):
                    if time.monotonic() > end:
                        raise F4Error("the stub's USB port did not come back within %d s: power-cycle the radio "
                                      "(RadioFoundry starts again, unless an install was cut short: then the radio "
                                      "needs its bootloader's update mode) and check the cable" % PORT_WAIT_S)
                    time.sleep(0.3)
        self.log("%s stub v%d: %d KB flash, security byte 0x%02X, %s, USB %s" % (
            self.t.label, self.version, self.flash_kb, self.rdp,
            "configured for the %s" % BOARDS[self.board]["name"] if self.board else
            ("SPI flash %d KB (JEDEC %s)" % (self.spi_size // 1024, self.spi_id) if self.spi_size else
             "not configured yet" if self.version >= self.t.config_version else "no SPI flash"),
            "adopted from RadioFoundry" if self.adopted else "enumerated again"))

    def peek(self, addr, n):
        return self.request(OP_PEEK, addr.to_bytes(4, "big") + n.to_bytes(2, "big"))

    def committed(self, board_id):
        """Whether the application's first word (the commit, programmed last) is there: an install cut short leaves
        it erased, and the bootloader doesn't start the application"""
        return int.from_bytes(self.peek(BOARDS[board_id]["boot_end"], 4), "little") != 0xFFFFFFFF

    @staticmethod
    def mem_byte(mem):
        return b"" if mem == MEM_INTERNAL else bytes([mem])

    def need_spi(self):
        if not self.spi_size:
            raise F4Error("the %s stub found no SPI flash (stub version %d%s)" % (
                self.t.label, self.version,
                ", not configured: pass --board" if self.version >= self.t.config_version and self.board is None else ""))

    def sums(self, addr, count, mem=MEM_INTERNAL):
        """[(crc32, blank)] per 4 KB block from addr (internal flash, or the SPI flash from 0)."""
        out = []
        while count > 0:
            k = min(count, SUM_MAX)
            # internal flash reads at memory speed; the SPI flash at about 0.5 MB/s
            r = self.request(OP_SUMS, addr.to_bytes(4, "big") + k.to_bytes(2, "big") + self.mem_byte(mem),
                             timeout=1.0 + k * (0.01 if mem == MEM_INTERNAL else 0.02))
            if len(r) != 5 * k:
                raise F4Error("SUMS reply is %d bytes, wanted %d" % (len(r), 5 * k))
            out += [(int.from_bytes(r[i * 5:i * 5 + 4], "big"), r[i * 5 + 4] == 1) for i in range(k)]
            addr += k * BLOCK
            count -= k
        return out

    def read_flash(self, addr, n, mem=MEM_INTERNAL):
        """n bytes (a multiple of 4 KB) from addr, every block checked against the stub's CRC-32."""
        if addr % BLOCK or n % BLOCK:
            raise F4Error("reads are whole 4 KB blocks")
        out = bytearray()
        a = addr
        fails = 0
        while a < addr + n:
            count = min(READ_PACK, (addr + n - a) // BLOCK)
            try:
                self.port.reset_input_buffer()
                payload = a.to_bytes(4, "big") + bytes([count, 0]) + self.mem_byte(mem)
                self.port.write(bytes([0x02, OP_READ, 0, len(payload), stubtool.sum8(payload), 0x03]) + payload)
                for i in range(count):
                    status, r = self.read_frame(2.0)
                    if status != OK:
                        raise F4Error("READ at 0x%08X refused: status 0x%02X" % (a, status))
                    if len(r) < 7 or len(r) != 7 + ((r[5] << 8) | r[6]):
                        raise stubtool.FrameError("READ record malformed")
                    blk = self.unpack(int.from_bytes(r[:4], "big"), r[4], r[7:])
                    if blk is None:
                        raise stubtool.FrameError("0x%08X: block does not match the stub's CRC" % a)
                    out += blk
                    a += BLOCK
                fails = 0
            except stubtool.FrameError as e:
                fails += 1
                if fails > self.retries:
                    raise F4Error("0x%08X: no clean read after %d tries (%s)" % (a, fails, e))
                self.log("0x%08X: %s, reading again" % (a, e))
                self.drain()
        return bytes(out)

    def protect(self):
        """The protected regions (board.toml [[flash.protect]], rfoundry/protect.py) of the board the stub is configured
        for. Every erase and program below checks them first, whoever calls it."""
        return BOARDS[self.board].get("protect", []) if self.board in BOARDS else []

    def guard(self, mem, start, end, action="write"):
        try:
            protect.check(self.protect(), mem, start, end, action)
        except protect.ProtectedError as e:
            raise F4Error(str(e))

    def erase(self, sector):
        sec = {i: (a, n) for i, a, n in self.sectors()}
        if sector in sec:
            self.guard("progmem", sec[sector][0] - FLASH_BASE, sum(sec[sector]) - FLASH_BASE, "erase")
        # One byte up to sector 255, two (big endian) past it: a stub that reports a map that large takes them
        num = bytes([sector]) if sector < 256 else sector.to_bytes(2, "big")
        self.request(OP_ERASE, num + self.t.magic.to_bytes(4, "big"), retries=0, timeout=ERASE_TIMEOUT)

    def program(self, addr, data):
        """Program data (a multiple of 4 bytes) at addr in pieces of up to 4 KB, skipping all-0xFF pieces (erased)."""
        if addr % 4 or len(data) % 4:
            raise F4Error("program 0x%08X+%d: words only" % (addr, len(data)))
        self.guard("progmem", addr - FLASH_BASE, addr + len(data) - FLASH_BASE)
        for off in range(0, len(data), BLOCK):
            piece = data[off:off + BLOCK]
            if piece != b"\xff" * len(piece):
                self.request(OP_PROGRAM, (addr + off).to_bytes(4, "big") + piece, retries=0, timeout=2.0)

    def reset_chip(self):
        """System reset: the bootloader runs, then the application (or stays in its update mode if the application's
        first word is blank)."""
        self.request(OP_RESET, self.t.magic.to_bytes(4, "big"), retries=0)

    # ---- whole-image work
    def check_board(self, board_id=None):
        """The flash the stub reports must hold the board's (the application and its codec), on the map of the board's
        target"""
        if not self.flash_kb:
            raise F4Error("the chip reports no flash")
        if board_id is None:
            return
        b = BOARDS[board_id]
        end = max(hi for _, hi in b["owned"] + ([b["codec"]] if b["codec"] else []))
        have = self.sectors()
        if not have or have[-1][1] + have[-1][2] < end:
            raise F4Error("the %s stub sees %d KB of flash; the %s's runs to 0x%08X" % (
                self.t.label, self.flash_kb, b["name"], end))

    def commit_sector(self, board_id):
        """The sector holding the board's application base: erased first, its first word programmed last (the commit)"""
        s = sector_of(self.sectors(), BOARDS[board_id]["boot_end"])
        if s is None:
            raise F4Error("the %s's application base 0x%08X is not a sector start of the %s stub's map" % (
                BOARDS[board_id]["name"], BOARDS[board_id]["boot_end"], self.t.label))
        return s[0]

    def plan(self, board_id, segments):
        """{sector index: new content} for every sector that holds firmware-owned flash, and which of those differ
        from the radio. Owned bytes come from the segments (0xFF where they have none); the rest is read back. A
        segment that covers the codec sectors whole (load_segments) makes them owned too."""
        base = BOARDS[board_id]["boot_end"]
        owned = list(BOARDS[board_id]["owned"])
        codec = BOARDS[board_id]["codec"]
        if codec and any(a == codec[0] and len(d) == codec[1] - codec[0] for a, d in segments):
            owned.append(codec)
        for addr, data in segments:
            if not any(lo <= addr and addr + len(data) <= hi for lo, hi in owned):
                raise F4Error("image data at 0x%08X..0x%08X is outside the flash the firmware owns on the %s (%s): a "
                              "wrong board?" % (addr, addr + len(data) - 1, BOARDS[board_id]["name"],
                              ", ".join("0x%08X..0x%08X" % (lo, hi - 1) for lo, hi in owned)))
        if not segments or segments[0][0] != base or len(segments[0][1]) < 8:
            raise F4Error("the image must start at 0x%08X with the vector table" % base)
        sp = int.from_bytes(segments[0][1][:4], "little")
        if sp & 0x2FFE0000 != 0x20000000:
            raise F4Error("the image's first word 0x%08X is not a RAM stack pointer: the bootloader would not start it" % sp)
        new, changed, kept = {}, [], {}
        for idx, saddr, size in self.sectors():
            parts = [(max(lo, saddr), min(hi, saddr + size)) for lo, hi in owned if lo < saddr + size and hi > saddr]
            if not parts:
                continue
            whole = parts == [(saddr, saddr + size)]
            buf = bytearray(b"\xff" * size) if whole else bytearray(self.read_flash(saddr, size))
            if not whole:
                kept[idx] = bytes(buf)
            for lo, hi in parts:
                buf[lo - saddr:hi - saddr] = b"\xff" * (hi - lo)
            for addr, data in segments:
                lo, hi = max(addr, saddr), min(addr + len(data), saddr + size)
                if lo < hi:
                    buf[lo - saddr:hi - saddr] = data[lo - addr:hi - addr]
            new[idx] = bytes(buf)
            have = self.sums(saddr, size // BLOCK)
            if any(zlib.crc32(buf[i * BLOCK:(i + 1) * BLOCK]) != crc for i, (crc, _) in enumerate(have)):
                changed.append(idx)
        if codec and codec not in owned:
            self.guard_codec(codec, [i for i in changed if i in new], {i: (a, s) for i, a, s in f405_sectors(self.flash_kb)})
        return new, changed, kept

    def guard_codec(self, codec, changed, sec):
        """Refuse a plain image that would erase a sector holding the radio's codec, before any erase. The codec's
        descriptor at the end of the codec flash says where every window is (docs/spec/codec-placement.md); a codec
        placed by an earlier release can lie in what is now the application's flash. Moving it takes a build merged
        with the codec, which rfoundry and the web flasher make from a copy read back from the radio first."""
        at = codec[1] - DESC_LEN
        w = struct.unpack_from("<%dI" % (DESC_LEN // 4), self.read_flash(codec[1] - BLOCK, BLOCK), BLOCK - DESC_LEN)
        if w[0] != DESC_MAGIC or w[1] != 1 or not 0 < w[6] <= 5:
            return
        wins = [(w[3], w[4])] + [(w[7 + 3 * i], w[8 + 3 * i]) for i in range(w[6])]
        hit = sorted({i for i in changed for a, n in wins if a < sum(sec[i]) and a + n > sec[i][0]})
        if hit:
            raise CodecGuardError("sector(s) %s hold the radio's codec (its descriptor at 0x%08X says so), which this build "
                          "would erase: nothing was written. Install with rfoundry flash or the web flasher, which read "
                          "the codec back and move it, or write a build merged with the codec (_codec.bin)"
                          % (", ".join(map(str, hit)), at))

    def write_image(self, board_id, segments, backup_dir=None, progress=None):
        """Install a build. Order (the stub's interlock enforces it): erase the commit sector (the one holding the
        application base) first, so the bootloader stays in its update mode from here until the end; erase and program
        every other changed sector; program the commit sector except its first word; verify everything by CRC; program
        the first word (the commit); verify it. Returns (written, unchanged)."""
        self.check_board(board_id)
        self.need_board(board_id)
        base = BOARDS[board_id]["boot_end"]
        first = self.commit_sector(board_id)
        new, changed, kept = self.plan(board_id, segments)
        sec = {i: (a, s) for i, a, s in self.sectors()}
        for idx in changed:			# refused before the first erase, not halfway through
            self.guard("progmem", sec[idx][0] - FLASH_BASE, sum(sec[idx]) - FLASH_BASE, "erase")
        if not changed:
            return 0, len(new)
        for idx in changed:
            if idx in kept:			# bytes that are not ours: a copy first
                if backup_dir is None:
                    raise F4Error("sector %d holds bytes that are not the firmware's (the codec): give a backup "
                                  "directory outside any git tree" % idx)
                path = os.path.join(backup_dir, "%s_sector%d_0x%08X.bin" % (board_id, idx, sec[idx][0]))
                if inside_git_tree(path):
                    raise F4Error("%s is inside a git work tree: flash contents are never written there" % path)
                with open(path, "wb") as f:
                    f.write(kept[idx])
                self.log("sector %d's current content saved to %s (it holds codec bytes)" % (idx, path))
        order = [first] + [i for i in changed if i != first]
        steps = len(order)
        self.install_started = True
        n = 0
        committing = False
        try:
            self.erase(first)		# a failure in it leaves the commit sector partly erased: no longer committed either
            for n, idx in enumerate(order[1:], 1):
                if progress:
                    progress(n, steps)
                a, _ = sec[idx]
                self.sector_again("sector %d" % idx, lambda: (self.erase(idx), self.program(a, new[idx])))
            n = steps
            if progress:
                progress(steps, steps)
            self.sector_again("sector %d" % first, lambda: self.program(base + 4, new[first][4:]),
                              lambda: (self.erase(first), self.program(base + 4, new[first][4:])))
            expect = {i: new[i] for i in order}
            expect[first] = b"\xff\xff\xff\xff" + new[first][4:]
            bad = [i for i in order if self.differs(sec[i][0], expect[i])]
            if bad:
                raise F4Error("verify before the commit: sector(s) %s differ" % bad)
            committing = True
            try:
                self.program(base, new[first][:4])
            except stubtool.StatusError:
                raise
            except stubtool.DumpError as e:
                # Its reply lost: the word may be in. Written or still erased, the CRC below says which
                self.resync("the commit word", e)
                if not self.committed(board_id):
                    self.program(base, new[first][:4])
            if self.differs(base, new[first][:BLOCK]):
                raise F4Error("the commit word did not verify")
        except (stubtool.DumpError, OSError) as e:
            # From the first erase on, any failure leaves the radio in DFU. Said plainly: a bare "cable pulled" or
            # "no answer" read as harmless, and a script that went on (reset, cleanup) left the owner to find it
            cause = failure_cause(e, self.port)
            raise UncommittedError(commit_note(board_id, cause) if committing else
                                   uncommitted_note(board_id, n or 1, steps, cause)) from e
        except KeyboardInterrupt:
            # Stopped by hand: the same state, said before the stop goes on (main prints only "stopped")
            self.log(commit_note(board_id, "stopped by hand") if committing else
                     uncommitted_note(board_id, n or 1, steps, "stopped by hand"))
            raise
        return len(order), len(new) - len(order)

    def resync(self, what, e):
        """After a request with no clean reply: let the stub finish what it was doing, drop whatever came late, and
        check it answers again (else the error stands)"""
        self.log("%s: %s; once more" % (what, e))
        time.sleep(0.3)
        self.port.reset_input_buffer()
        self.request(OP_HELLO, retries=2, timeout=0.5)

    def sector_again(self, what, job, again=None):
        """job (a sector's erase and program), and once more (again, else job) when a request in it had no clean reply.
        The stub may have done the request whose reply was lost: a program again over it is refused (not blank), so the
        second try erases the sector first. A refusal (a status) is not retried"""
        try:
            job()
        except stubtool.StatusError:
            raise
        except stubtool.DumpError as e:
            self.resync(what, e)
            (again or job)()

    def differs(self, addr, data):
        sums = self.sums(addr, len(data) // BLOCK)
        return any(zlib.crc32(data[i * BLOCK:(i + 1) * BLOCK]) != crc for i, (crc, _) in enumerate(sums))

    def verify_file(self, data, start=FLASH_BASE, mem=MEM_INTERNAL):
        """Block addresses where the flash differs from data (a whole number of 4 KB blocks from start)."""
        sums = []
        for off in range(0, len(data) // BLOCK, 256):         # 1 MB per request: a slow SPI flash stays in its time-out
            sums += self.sums(start + off * BLOCK, min(256, len(data) // BLOCK - off), mem)
        return [start + i * BLOCK for i, (crc, _) in enumerate(sums) if zlib.crc32(data[i * BLOCK:(i + 1) * BLOCK]) != crc]

    def spi_erase(self, addr):
        self.guard("data", addr, addr + BLOCK, "erase")
        self.request(OP_XERASE, addr.to_bytes(4, "big") + self.t.magic.to_bytes(4, "big"), retries=0, timeout=2.0)

    def spi_write(self, data, start=0, progress=None):
        """Write data (whole 4 KB sectors) into the SPI flash from start: only the sectors whose CRC differs are erased
        and programmed (blank pieces skipped), each read back by the stub, then all checked again. A restore: the
        board's protected regions are carved out, so the radio keeps its own factory data there whatever the file
        holds. Returns (written, unchanged); protected sectors count as unchanged."""
        self.need_spi()
        self.need_board()
        if start % BLOCK or len(data) % BLOCK or start + len(data) > self.spi_size:
            raise F4Error("SPI flash writes are whole 4 KB sectors inside the chip's %d KB" % (self.spi_size // 1024))
        keep = protect.overlapping(self.protect(), "data", start, start + len(data))
        if keep:
            self.log("left as the radio has them (protected): %s" % "; ".join(protect.describe(p) for p in keep))
        free = set(protect.carved_units(self.protect(), "data", start, start + len(data), BLOCK))
        todo = [a for a in self.verify_file(data, start, MEM_SPI) if a in free]
        for n, a in enumerate(todo, 1):
            sec = data[a - start:a - start + BLOCK]
            self.spi_erase(a)
            for off in range(0, BLOCK, 1024):
                piece = sec[off:off + 1024]
                if piece != b"\xff" * len(piece):
                    self.request(OP_XPROGRAM, (a + off).to_bytes(4, "big") + piece, retries=0, timeout=2.0)
            if progress:
                progress(n, len(todo))
        bad = [a for a in self.verify_file(data, start, MEM_SPI) if a in free] if todo else []
        if bad:
            raise F4Error("SPI flash verify: %d sector(s) differ, first at 0x%06X" % (len(bad), bad[0]))
        return len(todo), len(data) // BLOCK - len(todo)

    # ---- the SPI flash's security registers (docs/spec/stub-stm32f4.md 6.2): three 256-byte registers, which the
    # DM-1701 family's factory fills with calibration (1, 2) and flags (3). Each has a one-time lock bit in status
    # register 2 (LB1-LB3); nothing here, or in the stub, ever writes a status register
    def need_sreg(self):
        self.need_spi()
        if self.version < SREG_VERSION:
            raise F4Error("this stub (protocol %d) has no security register ops: restart the radio and enter again "
                          "with this tool's stub" % self.version)
        if self.spi_id[:2] != "%02x" % SREG_MFR:
            raise F4Error("the SPI flash (JEDEC %s) is not a Winbond part: its security register commands are not "
                          "known, nothing sent" % self.spi_id)

    def sr2(self):
        """Status register 2 (read only)"""
        self.need_sreg()
        r = self.request(OP_SREAD, b"\x00")
        if len(r) != 1:
            raise F4Error("SREAD 0 reply is %d bytes, wanted 1" % len(r))
        return r[0]

    @staticmethod
    def sreg_locks(sr2):
        """[locked] for registers 1-3, from status register 2's LB1-LB3"""
        return [bool(sr2 & (SR2_LB1 << i)) for i in range(SREG_COUNT)]

    def sreg_read(self, reg):
        """(status register 2, register reg's 256 bytes), checked against the stub's CRC-32"""
        self.need_sreg()
        if not 1 <= reg <= SREG_COUNT:
            raise F4Error("security registers are 1 to %d" % SREG_COUNT)
        for _ in range(self.retries + 1):
            r = self.request(OP_SREAD, bytes([reg]))
            if len(r) != 5 + SREG_LEN:
                raise F4Error("SREAD %d reply is %d bytes, wanted %d" % (reg, len(r), 5 + SREG_LEN))
            data = bytes(r[5:])
            if zlib.crc32(data) & 0xFFFFFFFF == int.from_bytes(r[1:5], "big"):
                return r[0], data
            self.log("security register %d: CRC mismatch, reading again" % reg)
        raise F4Error("security register %d: no read matching the stub's CRC after %d tries" % (reg, self.retries + 1))

    def sreg_read_all(self):
        """(status register 2, the three registers: 768 bytes)"""
        out, sr2 = b"", 0
        for reg in range(1, SREG_COUNT + 1):
            sr2, data = self.sreg_read(reg)
            out += data
        return sr2, out

    @staticmethod
    def sreg_slice(data, reg):
        return data[(reg - 1) * SREG_LEN:reg * SREG_LEN]

    def sreg_write(self, data, backup_dir):
        """Put data (768 bytes: registers 1-3) into the security registers, writing only the registers that differ.
        Refused before anything is sent when a register to write is locked, or data has another length. The current
        content is saved to backup_dir first (never inside a work tree). Each register is erased, programmed and read
        back by the stub, then all three are read again here. Returns the registers written."""
        self.need_board()
        self.need_sreg()
        if len(data) != SREG_COUNT * SREG_LEN:
            raise F4Error("security register data is %d bytes, not %d (registers 1-%d): nothing written"
                          % (len(data), SREG_COUNT * SREG_LEN, SREG_COUNT))
        sr2, have = self.sreg_read_all()
        todo = [reg for reg in range(1, SREG_COUNT + 1) if self.sreg_slice(have, reg) != self.sreg_slice(data, reg)]
        if not todo:
            return []
        for reg in todo:		# factory calibration and flags: refused, not carved (a register is all or nothing)
            self.guard("secreg", (reg - 1) * SREG_LEN, reg * SREG_LEN)
        locked = [reg for reg in todo if self.sreg_locks(sr2)[reg - 1]]
        if locked:
            raise F4Error("security register(s) %s differ but are locked for good (status register 2 = 0x%02X): "
                          "nothing written" % (", ".join(map(str, locked)), sr2))
        if backup_dir is None:
            raise F4Error("give a backup directory: the security registers' current content is saved first")
        path = os.path.join(backup_dir, "%s_secreg_%s.bin" % (self.board, time.strftime("%Y%m%d-%H%M%S")))
        if inside_git_tree(path):
            raise F4Error("%s is inside a work tree: factory calibration is never written there" % path)
        with open(path, "wb") as f:
            f.write(have)
        self.log("security registers' current content saved to %s" % path)
        for reg in todo:
            try:
                self.request(OP_SWRITE, bytes([reg]) + self.t.magic.to_bytes(4, "big") + self.sreg_slice(data, reg),
                             retries=0, timeout=SREG_TIMEOUT)
            except stubtool.DumpError as e:
                raise F4Error("security register %d: %s (0x0F: refused, locked; 0x10: did not read back as written). "
                              "The old content is in %s" % (reg, e, path))
        _, now = self.sreg_read_all()
        bad = [reg for reg in range(1, SREG_COUNT + 1) if self.sreg_slice(now, reg) != self.sreg_slice(data, reg)]
        if bad:
            raise F4Error("security register(s) %s differ after the write. The old content is in %s"
                          % (", ".join(map(str, bad)), path))
        return todo

    def dump(self, path, start=FLASH_BASE, end=None, progress=None, mem=MEM_INTERNAL):
        if end is None:
            end = start + (self.spi_size if mem == MEM_SPI else self.flash_kb * 1024)
        if inside_git_tree(path):
            raise F4Error("%s is inside a git work tree: a flash dump holds the stock bootloader and the codec, which "
                          "are never committed" % path)
        with open(path, "wb") as f:
            a = start
            while a < end:
                n = min(64 * BLOCK, end - a)
                f.write(self.read_flash(a, n, mem))
                a += n
                if progress:
                    progress(a, end)


def board_from_version(radio):
    """The board id from a running RadioFoundry's debug link VERSION reply (board=...), or None."""
    r = radio.dl_request(0x02, b"")
    if not r or r[0] != 0:
        return None
    for line in r[1:].decode("ascii", "replace").splitlines():
        if line.startswith("board="):
            return board_for(line[6:].strip())
    return None


def stub_stack_top(image):
    """The initial stack pointer the image's entry code loads, or None if the image does not start with a stub's entry
    (f4stub_entry, gd32stub_entry, at32stub_entry): `ldr rN, [pc, #imm]` and `mov sp, rN`, the literal in the pool after the branch."""
    if len(image) < 8 or image[1] & 0xF8 != 0x48:
        return None
    rn = image[1] & 7
    if int.from_bytes(image[2:4], "little") != 0x4685 | (rn << 3):
        return None
    lit = 4 + image[0] * 4                     # Thumb LDR literal: Align(PC, 4) + imm8 * 4, PC = 4 here
    if lit + 4 > len(image):
        return None
    return int.from_bytes(image[lit:lit + 4], "little")


# The image header (stub/stm32f4/f4stub_header.h, stub/gd32f30x/gd32stub_header.h, stub/at32f43x/at32stub_header.h;
# docs/spec/stub-stm32f4.md 3.1, stub-gd32f30x.md 3, stub-at32f43x.md 3): 16 bytes at offset 0x10, little endian, the magic naming the target. RadioFoundry started with
# CONFIG_WATCHDOG enters only a stub whose header has the magic, a version of at least the target's hdr_min_version and
# the feed flag. --self-test checks these numbers against the headers
HDR_OFFSET, HDR_MAGIC, HDR_LAYOUT, HDR_SIZE = 0x10, 0x48533446, 1, 16
HDR_VERSION_FEEDS_IWDG, HDR_FLAG_FEEDS_IWDG = 3, 0x1
HDR_FLAG_FEEDS = HDR_FLAG_FEEDS_IWDG           # bit 0 on every target: feeds the watchdog the target has


def stub_header(image):
    """The image header as a dict (target, layout, size, version, flags, feeds: it feeds its target's watchdog;
    feeds_iwdg: the same for an STM32F4 image), or None when the image has none (every STM32F4 stub before version 3)
    or names no target."""
    if len(image) < HDR_OFFSET + HDR_SIZE:
        return None
    magic, layout, size, version, flags = struct.unpack_from("<IHHII", image, HDR_OFFSET)
    t = next((t for t in TARGETS.values() if t.hdr_magic == magic), None)
    if t is None or layout < HDR_LAYOUT or size < HDR_SIZE:
        return None
    feeds = version >= t.hdr_min_version and bool(flags & HDR_FLAG_FEEDS)
    return {"target": t.key, "layout": layout, "size": size, "version": version, "flags": flags, "feeds": feeds,
            "feeds_iwdg": feeds and t.key == "stm32f4"}


def image_target(image):
    """The target a stub image is built for: its header's, or for a header-less image (STM32F4 before version 3) the
    target whose HELLO name it carries. None when neither tells."""
    h = stub_header(image)
    if h is not None:
        return h["target"]
    if len(image) >= HDR_OFFSET + 4 and struct.unpack_from("<I", image, HDR_OFFSET)[0] in [
            t.hdr_magic for t in TARGETS.values()]:
        return None                            # a header too short or of an unknown layout
    return next((t.key for t in TARGETS.values() if t.hdr_magic == HDR_MAGIC and t.hello in image), None)


def check_stub_fits(image, load, size, target=None):
    """Refuse an image that is not a stub of the target (None: any target), or a span RadioFoundry reports that is not
    where that stub runs. RadioFoundry stages the image in a buffer and copies it to its link address before the jump
    (docs/spec/debuglink.md 3.18), so the HR_C7000 rule (bss and stack inside the span) does not apply: after the jump
    the stub owns its RAM."""
    top = stub_stack_top(image)
    key = image_target(image)
    want = TARGETS[target].label if target else "a flash stub"
    if top is None or key is None or TARGETS[key].hello not in image:
        raise F4Error("this does not look like %s image (no stub entry code or header at its start)" % (
            "the %s stub" % want if target else want))
    t = TARGETS[key]
    if target is not None and key != target:
        raise F4Error("this is the %s stub image; this radio takes the %s stub" % (t.label, TARGETS[target].label))
    if load != t.run:
        raise F4Error("RadioFoundry reports its stub span at 0x%X; the %s stub runs at 0x%X" % (load, t.label, t.run))
    if not t.run + len(image) < top <= t.run + t.ram:
        raise F4Error("this stub image's stack top 0x%X is outside the RAM it runs in (0x%X-0x%X)"
                      % (top, t.run, t.run + t.ram))


def describe_stub(image):
    key = image_target(image)
    t = TARGETS.get(key)
    h = stub_header(image)
    if t is None:
        return "stub image of no known target (%d bytes)" % len(image)
    if h is None:
        return "%s stub image (%d bytes, no header: older than version %d, which a watchdog build refuses)" % (
            t.label, len(image), t.hdr_min_version)
    return "%s stub image v%d (%d bytes%s)" % (t.label, h["version"], len(image),
                                               ", feeds the %s" % t.watchdog if h["feeds"] else "")


def embedded(target):
    """(sha256, base64 lines) of the target's embedded build, () when none is embedded yet"""
    var = TARGETS[target].var
    return globals()[var + "_SHA256"], globals()[var + "_B64"]


def stub_image(target="stm32f4"):
    """The target's embedded stub build, checked against its SHA-256"""
    sha, b64 = embedded(target)
    if not b64:
        raise F4Error("no %s stub is embedded in this tool" % TARGETS[target].label)
    blob = zlib.decompress(base64.b64decode("".join(b64)))
    if hashlib.sha256(blob).hexdigest() != sha:
        raise F4Error("the embedded %s stub fails its own checksum" % TARGETS[target].label)
    return blob


def embed(path):
    """Rewrite the embedded stub of the build's target (its header says which) in this file from a build"""
    blob = open(path, "rb").read()
    key = image_target(blob)
    if key is None or stub_stack_top(blob) is None:
        raise F4Error("%s is not a stub build of a known target" % path)
    var = TARGETS[key].var
    b64 = base64.b64encode(zlib.compress(blob, 9)).decode()
    lines = ["# --- %s begin (f4stub.py --embed rewrites everything up to the end marker)" % var,
             '%s_SHA256 = "%s"' % (var, hashlib.sha256(blob).hexdigest()), "%s_B64 = (" % var]
    lines += ['    "%s"' % b64[i:i + 104] for i in range(0, len(b64), 104)]
    lines += [")", "# --- %s end" % var]
    me = os.path.abspath(__file__)
    text = open(me).read()
    a = text.index("# --- %s begin" % var)
    b = text.index("# --- %s end" % var) + len("# --- %s end" % var)
    open(me, "w").write(text[:a] + "\n".join(lines) + text[b:])
    print("embedded %s (%s): %d bytes, sha256 %s" % (path, TARGETS[key].label, len(blob),
                                                     hashlib.sha256(blob).hexdigest()))


def leave_stub(radio, a, board, log=print):
    """After a refusal that wrote nothing: reset the radio out of the stub, so it starts its firmware as before, and
    say how to leave the stub by hand if the reset did not get through."""
    cmd = "stubtool.py %s --attach --board %s --boot reset" % (getattr(a, "port", None) or "PORT", board)
    try:
        radio.reset_chip()
        log("nothing was written; the radio was reset out of the stub and starts its firmware as before")
    except (stubtool.DumpError, OSError) as e:
        log("nothing was written, but the reset out of the stub failed (%s)" % e)
    log("if the radio still runs the stub, leave it with: %s" % cmd)


def run(a, port, reopen, log=print):
    """stubtool.py's branch for the radios in BOARDS: a is its parsed arguments, port the open serial port."""
    board = a.board
    radio = F4Radio(port, log=log, retries=a.retries, reopen=reopen,
                    target=BOARDS[board]["target"] if board in BOARDS else None)
    if a.rfoundry_enter:
        found = board_from_version(radio)
        if board is None:
            board = found
        elif found is not None and found != board:
            raise F4Error("the radio says it is a %s, not a %s" % (found, board))
        radio.target = BOARDS[board]["target"] if board else "stm32f4"     # a radio that names no board: as before
        image = open(a.rfoundry_stub, "rb").read() if a.rfoundry_stub else stub_image(radio.target)
        log(describe_stub(image))
        radio.rfoundry_enter(image, radio.t.run, board=board)
    else:
        radio.attach()
        if board is None and radio.board is not None:
            board = radio.board            # a stub configured by an earlier run
    radio.check_board(board)
    radio.configure(board)
    if a.write_app:
        if board is None:
            raise F4Error("which radio? pass --board (%s)" % ", ".join(sorted(BOARDS)))
        segs = load_segments(a.write_app, board)
        t0 = time.monotonic()
        try:
            nw, nk = radio.write_image(board, segs, backup_dir=a.backup_dir or os.path.expanduser("~"),
                                       progress=lambda i, n: log("sector step %d of %d" % (i, n)))
        except CodecGuardError:
            leave_stub(radio, a, board, log)
            raise
        except (OSError, stubtool.DumpError) as e:
            if not radio.install_started:
                raise
            raise F4Error("%s\nThe install stopped part way: the application is not committed, and the bootloader won't "
                          "start it (some then start nothing until their update-mode keys). Don't reset the radio "
                          "or switch it off: reconnect the port if it dropped, then run the same write again with "
                          "--attach --board %s --write-app %s" % (e, board, a.write_app))
        log("%s: %s, %d sector(s) written, %d unchanged, verified by CRC, %.0f s" % (
            a.write_app, " + ".join("%d bytes at 0x%08X" % (len(d), ad) for ad, d in segs), nw, nk, time.monotonic() - t0))
    if a.peek:
        addr, n = stubtool.parse_range(a.peek, 0)
        data = b"".join(radio.peek(addr + i, min(1024, n - i)) for i in range(0, n, 1024))
        for i in range(0, len(data), 16):
            log("%08X  %s" % (addr + i, data[i:i + 16].hex(" ")))
    if a.verify_progmem:
        data = open(a.verify_progmem, "rb").read()
        bad = radio.verify_file(data[:len(data) // BLOCK * BLOCK])
        log("internal flash vs %s: %s" % (a.verify_progmem, "identical" if not bad else
            "%d blocks differ, first at 0x%08X" % (len(bad), bad[0])))
    if a.progmem:
        lo, hi = stubtool.parse_range(a.progmem_range, radio.flash_kb * 1024)
        t0 = time.monotonic()
        radio.dump(a.progmem, FLASH_BASE + lo // BLOCK * BLOCK, FLASH_BASE + (hi + BLOCK - 1) // BLOCK * BLOCK)
        log("%s: internal flash 0x%X..0x%X in %.0f s; sha256 %s" % (a.progmem, lo, hi, time.monotonic() - t0,
                                                                    stubtool.fingerprint(a.progmem)))
    if getattr(a, "nand", None) or getattr(a, "verify_nand", None):
        # A board whose stub record names an SPI NAND: the stub serves it as the external memory, read only
        if not (board in BOARDS and BOARDS[board].get("spi_nand")):
            raise F4Error("the %s has no SPI NAND the stub reads (board.toml [flash.stub] spi_nand)" % (board or "radio"))
        if not radio.spi_size:
            raise F4Error("the %s stub found no SPI NAND answering (stub version %d)" % (radio.t.label, radio.version))
    if getattr(a, "verify_nand", None):
        data = open(a.verify_nand, "rb").read()
        start = stubtool.parse_range(a.nand_range, radio.spi_size)[0] if a.nand_range else 0
        bad = radio.verify_file(data[:len(data) // BLOCK * BLOCK], start, MEM_SPI)
        log("SPI NAND vs %s: %s" % (a.verify_nand, "identical" if not bad else
            "%d blocks differ, first at 0x%08X" % (len(bad), bad[0])))
    if getattr(a, "nand", None):
        lo, hi = stubtool.parse_range(a.nand_range, radio.spi_size)
        lo, hi = lo // BLOCK * BLOCK, min(radio.spi_size, (hi + BLOCK - 1) // BLOCK * BLOCK)
        t0 = time.monotonic()
        radio.dump(a.nand, lo, hi, mem=MEM_SPI)
        log("%s: SPI NAND 0x%X..0x%X (main areas) in %.0f s; sha256 %s" % (a.nand, lo, hi, time.monotonic() - t0,
                                                                          stubtool.fingerprint(a.nand)))
    if a.q128 or a.verify_q128 or a.write_q128:
        radio.need_spi()
    if a.verify_q128:
        data = open(a.verify_q128, "rb").read()
        bad = radio.verify_file(data[:len(data) // BLOCK * BLOCK], 0, MEM_SPI)
        log("SPI flash vs %s: %s" % (a.verify_q128, "identical" if not bad else
            "%d blocks differ, first at 0x%06X" % (len(bad), bad[0])))
    if a.q128:
        lo, hi = stubtool.parse_range(a.q128_range, radio.spi_size)
        lo, hi = lo // BLOCK * BLOCK, min(radio.spi_size, (hi + BLOCK - 1) // BLOCK * BLOCK)
        t0 = time.monotonic()
        radio.dump(a.q128, lo, hi, mem=MEM_SPI)
        log("%s: SPI flash 0x%X..0x%X in %.0f s; sha256 %s" % (a.q128, lo, hi, time.monotonic() - t0,
                                                              stubtool.fingerprint(a.q128)))
    if a.write_q128:
        data = open(a.write_q128, "rb").read()
        start = stubtool.parse_range(a.q128_range, radio.spi_size)[0] if a.q128_range else 0
        t0 = time.monotonic()
        nw, nk = radio.spi_write(data, start, progress=lambda i, n: log("SPI sector %d of %d" % (i, n)) if i % 64 == 0 or i == n else None)
        log("%s: SPI flash from 0x%06X, %d sector(s) written, %d unchanged, verified by CRC, %.0f s" % (
            a.write_q128, start, nw, nk, time.monotonic() - t0))
    if a.secreg or a.write_secreg:
        def locks(sr2):
            return "status register 2 = 0x%02X, %s" % (sr2, ", ".join(
                "register %d %s" % (i + 1, "LOCKED (one-time)" if lk else "unlocked")
                for i, lk in enumerate(F4Radio.sreg_locks(sr2))))
        log("SPI flash security registers: %s" % locks(radio.sr2()))
    if a.secreg:
        if inside_git_tree(a.secreg):
            raise F4Error("%s is inside a git work tree: factory calibration is never written there" % a.secreg)
        _, data = radio.sreg_read_all()
        with open(a.secreg, "wb") as f:
            f.write(data)
        log("%s: security registers 1-3 (768 bytes, each checked by CRC); sha256 %s" % (
            a.secreg, stubtool.fingerprint(a.secreg)))
    if a.write_secreg:
        if not a.confirm_secreg:
            raise F4Error("--write-secreg rewrites the factory calibration: add --confirm-secreg")
        if board is None:
            raise F4Error("which radio? pass --board (%s)" % ", ".join(sorted(BOARDS)))
        data = open(a.write_secreg, "rb").read()
        done = radio.sreg_write(data, a.backup_dir or os.path.expanduser("~"))
        log("%s: %s" % (a.write_secreg, "security register(s) %s written, each read back" % ", ".join(map(str, done))
                        if done else "all three registers already hold it, nothing written"))
    if a.boot:
        if a.boot != "reset":
            raise F4Error("with these stubs --boot takes only reset")
        if board in BOARDS and not radio.committed(board) and not a.force:
            raise F4Error("the application at 0x%08X is not committed (an install was cut short): after a reset the "
                          "bootloader won't start it, and some start nothing until their update-mode keys. Finish "
                          "the install first: --attach --board %s --write-app IMAGE (--force resets anyway)"
                          % (BOARDS[board]["boot_end"], board))
        radio.reset_chip()
        log("reset sent: the bootloader starts the application")
    else:
        log(stubtool.restart_hint(board))
    return 0


# ---- self-test: the stub's rules simulated behind a fake serial port

class FakeF4:
    """The stub's protocol and safety rules (stub/common/stubeng.c) on a simulated 1 MB flash."""

    def __init__(self, flash, flash_kb=1024, fail_after=None, spi=None, version=None, target="stm32f4"):
        self.t = TARGETS[target]
        self.version = version = self.t.version if version is None else version
        self.record = b"" if version >= self.t.config_version else bytes([1]) + V2_WIRING     # version 2: wiring built in
        self.configs = 0
        self.flash = bytearray(flash)
        self.spi = bytearray(spi) if spi is not None else None
        self.flash_kb = flash_kb
        self.inb = bytearray()
        self.out = bytearray()
        self.timeout = 0.02
        self.erased, self.programs, self.resets = [], 0, 0
        self.fail_after = fail_after        # programs before the "cable" is pulled
        self.lose = {}                      # {op: [n, ...]}: the reply to that op's nth request (from 1) never comes
        self.seen = {}                      # ... the op's requests so far
        self.jedec = bytes([0xEF, 0x40, 0x18])
        # The security registers (version 5): 3 x 256 bytes, status register 2 (QE set, as many chips ship) and the
        # registers each SWRITE erased
        self.sregs = [bytearray((i * 17 + r * 5) & 0xFF for i in range(SREG_LEN)) for r in range(SREG_COUNT)]
        self.sr2 = 0x02
        self.sreg_writes = []
        self.crc_flips = 0
        self.escape = False                 # ESCAPE (version 7)

    def reset_input_buffer(self):
        self.out.clear()

    def flush(self):
        pass

    def close(self):
        pass

    def read(self, n):
        r = bytes(self.out[:n])
        del self.out[:n]
        return r

    def frame(self, st, body=b""):
        f = bytes([0x02, st, len(body) >> 8, len(body) & 0xFF, stubtool.sum8(body), 0x03]) + bytes(body)
        if self.escape:                     # f4stub_tx.h
            f = b"".join(bytes([0xFE, x & 1]) if x >= 0xFE else bytes([x]) for x in f)
        self.out += f

    def write(self, b):
        if self.fail_after is not None and self.programs >= self.fail_after:
            raise OSError("cable pulled")
        self.inb += b
        while len(self.inb) >= 6:
            n = (self.inb[2] << 8) | self.inb[3]
            if len(self.inb) < 6 + n:
                return
            op, body = self.inb[1], bytes(self.inb[6:6 + n])
            del self.inb[:6 + n]
            self.handle(op, body)

    def mem(self, p, base_len, addr):
        """(buffer, offset) for a SUMS / READ request's memory byte"""
        if len(p) > base_len and p[base_len] == MEM_SPI:
            return self.spi, addr
        return self.flash, addr - FLASH_BASE

    def w(self, addr):
        o = addr - FLASH_BASE
        return int.from_bytes(self.flash[o:o + 4], "little")

    def app_base(self, rec=None):
        """The configured application base (0 for none): the record's u32, at byte 8 (STM32F4) or 4 (GD32F30x,
        AT32F43x)"""
        rec = self.record if rec is None else rec
        at = 8 if self.t.key == "stm32f4" else 4
        return int.from_bytes(rec[at:at + 4], "big") if rec else 0

    def commit(self):
        """(index, addr, size) of the commit sector, the one holding the application base"""
        return sector_of(self.t.sectors(self.flash_kb), self.app_base())

    def base_ok(self, base):
        """CONFIG's application base rule: the STM32F4 stub takes only sector 3; the GD32F30x and AT32F43x stubs any
        sector start from their MIN_APP_BASE (0x08001000) inside the map"""
        if self.t.key == "stm32f4":
            return base == APP_BASE
        s = sector_of(self.t.sectors(self.flash_kb), base)
        return s is not None and base >= 0x08001000

    def handle(self, op, p):
        self.seen[op] = self.seen.get(op, 0) + 1
        if self.seen[op] in self.lose.get(op, ()):
            mark = len(self.out)
            self.handle_op(op, p)           # done, the reply lost on the way
            del self.out[mark:]
            return
        self.handle_op(op, p)

    def handle_op(self, op, p):
        if op in (OP_ERASE, OP_PROGRAM, OP_XERASE, OP_XPROGRAM, OP_SWRITE) and not self.record:
            return self.frame(NOCONFIG)
        if op == OP_HELLO:
            self.escape = False
            rec = self.record
            on = bool(rec) and self.version >= self.t.config_version
            body = (self.t.hello + bytes([self.version]) + (4104).to_bytes(2, "big")
                    + (self.flash_kb if self.t.key == "stm32f4" else min(self.flash_kb, 1024)).to_bytes(2, "big")
                    + bytes([0x55, 1 | (HELLO_CONFIGURED if on else 0)])
                    + self.app_base().to_bytes(4, "big")
                    + (len(self.spi) if self.spi and rec else 0).to_bytes(4, "big") + self.jedec)
            if self.version >= self.t.config_version:
                body += bytes([rec[0] if on else 0, len(rec)]) + rec
            self.frame(OK, body)
        elif op == OP_CONFIG and self.version >= self.t.config_version:
            self.configs += 1
            # The GD32F30x and AT32F43x stubs also take layout 2: layout 1 and an SPI NAND (8 more bytes)
            nand = self.t.key != "stm32f4" and len(p) == self.t.rec_len + 8 and p[1:2] == b"\x02"
            ok = ((len(p) == self.t.rec_len and p[1] == REC_LAYOUT) or nand) and p[0] != 0 \
                and self.base_ok(self.app_base(p)) and (self.t.key == "stm32f4" or p[2:4] == b"\0\0")
            self.record = bytes(p) if ok else b""
            self.frame(OK if ok else BADARG)
        elif op == OP_SUMS:
            a, k = int.from_bytes(p[:4], "big"), int.from_bytes(p[4:6], "big")
            mem, o = self.mem(p, 6, a)
            body = b""
            for i in range(k):
                blk = bytes(mem[o + i * BLOCK:o + (i + 1) * BLOCK])
                body += (zlib.crc32(blk) & 0xFFFFFFFF).to_bytes(4, "big") + bytes([blk == b"\xff" * BLOCK])
            self.frame(OK, body)
        elif op == OP_READ:
            a, k = int.from_bytes(p[:4], "big"), p[4]
            mem, o0 = self.mem(p, 6, a)
            for i in range(k):
                o = o0 + i * BLOCK
                blk = bytes(mem[o:o + BLOCK])
                blank = blk == b"\xff" * BLOCK
                data = b"" if blank else blk
                self.frame(OK, (zlib.crc32(blk) & 0xFFFFFFFF).to_bytes(4, "big") + bytes([2 if blank else 0])
                           + len(data).to_bytes(2, "big") + data)
        elif op == OP_PEEK:
            a, n = int.from_bytes(p[:4], "big"), int.from_bytes(p[4:6], "big")
            self.frame(OK, bytes(self.flash[a - FLASH_BASE:a - FLASH_BASE + n]))
        elif op == OP_ERASE:
            s = p[0]
            c, base = self.commit()[0], self.app_base()
            sec = self.t.sectors(self.flash_kb)
            if (int.from_bytes(p[1:5], "big") != self.t.magic or s < c or s >= len(sec)
                    or (s != c and self.w(base) != 0xFFFFFFFF)):
                return self.frame(REFUSED)
            _, a, size = sec[s]
            self.flash[a - FLASH_BASE:a - FLASH_BASE + size] = b"\xff" * size
            self.erased.append(s)
            self.frame(OK)
        elif op == OP_PROGRAM:
            a, data = int.from_bytes(p[:4], "big"), p[4:]
            _, ca, cn = self.commit()
            base = self.app_base()
            if a < base or (a + len(data) > ca + cn and self.w(base) != 0xFFFFFFFF):
                return self.frame(REFUSED)
            o = a - FLASH_BASE
            if self.flash[o:o + len(data)] != b"\xff" * len(data):
                return self.frame(REFUSED)
            self.flash[o:o + len(data)] = data
            self.programs += 1
            self.frame(OK)
        elif op == OP_XERASE:
            a = int.from_bytes(p[:4], "big")
            if int.from_bytes(p[4:8], "big") != self.t.magic:
                return self.frame(REFUSED)
            self.spi[a:a + BLOCK] = b"\xff" * BLOCK
            self.spi_erases = getattr(self, "spi_erases", 0) + 1
            self.frame(OK)
        elif op == OP_XPROGRAM:
            a, data = int.from_bytes(p[:4], "big"), p[4:]
            if self.spi[a:a + len(data)] != b"\xff" * len(data):
                return self.frame(REFUSED)
            self.spi[a:a + len(data)] = data
            self.frame(OK)
        elif op in (OP_SREAD, OP_SWRITE) and self.version >= SREG_VERSION:
            write = op == OP_SWRITE
            reg = p[0] if p else 99
            if (len(p) != (5 + SREG_LEN if write else 1) or not (1 if write else 0) <= reg <= SREG_COUNT
                    or not (self.spi and self.record) or self.jedec[0] != SREG_MFR):
                return self.frame(BADARG)
            if write and int.from_bytes(p[1:5], "big") != self.t.magic:
                return self.frame(REFUSED)
            if write:
                if self.sr2 & (SR2_LB1 << (reg - 1)):
                    return self.frame(REFUSED)
                self.sregs[reg - 1][:] = p[5:]
                self.sreg_writes.append(reg)
                return self.frame(OK)
            if reg == 0:
                return self.frame(OK, bytes([self.sr2]))
            data = bytes(self.sregs[reg - 1])
            crc = zlib.crc32(data) & 0xFFFFFFFF
            if self.crc_flips:              # a reply damaged on the way (the frame sum still right)
                self.crc_flips -= 1
                crc ^= 1
            self.frame(OK, bytes([self.sr2]) + crc.to_bytes(4, "big") + data)
        elif op == OP_RESET:
            self.resets += 1
            self.frame(OK)
        elif op == OP_ESCAPE and self.version >= 7:
            self.frame(OK)                  # plain, then the switch
            self.escape = len(p) == 1 and p[0] == 1
        else:
            self.frame(BADOP)


def self_test():
    fails = []

    def check(c, what):
        if not c:
            fails.append(what)
            print("FAIL: " + what)

    quiet = lambda *a: None
    # The image header: RadioFoundry with CONFIG_WATCHDOG enters only a stub whose header says it feeds the IWDG
    # (docs/spec/watchdog.md 3.1). The numbers here match f4stub_header.h, and the embedded image has the header
    import re
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    try:
        hdr_src = open(os.path.join(root, "stub", "stm32f4", "f4stub_header.h")).read()
    except OSError:
        hdr_src = None  # run outside the repository: only the image checks below
    if hdr_src is not None:
        defs = dict((m.group(1), int(m.group(2), 0)) for m in
                    re.finditer(r"#define\s+(F4STUB_\w+)\s+(0x[0-9A-Fa-f]+|\d+)u", hdr_src))
        for name, mine in (("F4STUB_HDR_OFFSET", HDR_OFFSET), ("F4STUB_HDR_MAGIC", HDR_MAGIC),
                           ("F4STUB_HDR_LAYOUT", HDR_LAYOUT), ("F4STUB_HDR_SIZE", HDR_SIZE),
                           ("F4STUB_VERSION_FEEDS_IWDG", HDR_VERSION_FEEDS_IWDG),
                           ("F4STUB_FLAG_FEEDS_IWDG", HDR_FLAG_FEEDS_IWDG)):
            check(defs.get(name) == mine, "f4stub.py's %s matches f4stub_header.h (%r, %r)" % (name, mine, defs.get(name)))
    h = stub_header(stub_image())
    check(h is not None, "the embedded stub has the image header")
    if h is not None:
        check(h["version"] >= HDR_VERSION_FEEDS_IWDG and h["flags"] & HDR_FLAG_FEEDS_IWDG and h["feeds_iwdg"],
              "the embedded stub's header: version %d >= %d and the feed flag" % (h["version"], HDR_VERSION_FEEDS_IWDG))
        if hdr_src is not None:
            check(h["version"] == defs.get("F4STUB_VERSION"), "the embedded stub is the current version (%d)" % h["version"])
    old = bytearray(stub_image())
    old[HDR_OFFSET:HDR_OFFSET + 4] = b"\0\0\0\0"
    check(stub_header(bytes(old)) is None, "an image without the magic has no header")
    old = bytearray(stub_image())
    old[HDR_OFFSET + 8:HDR_OFFSET + 12] = (HDR_VERSION_FEEDS_IWDG - 1).to_bytes(4, "little")
    check(not stub_header(bytes(old))["feeds_iwdg"], "a version before the feeds doesn't feed")
    boot = bytes((i * 7 + 1) & 0xFF for i in range(0xC000))

    def stock(seed):
        f = bytearray(b"\xff" * 0x100000)
        f[:0xC000] = boot
        f[0xC000:] = bytes((i * seed + 3) & 0xFF for i in range(0x100000 - 0xC000))
        f[0xC000:0xC004] = (0x2001FFFC).to_bytes(4, "little")
        return f

    def app(n, seed):
        d = bytearray((i * seed + (i >> 9)) & 0xFF for i in range(n))
        d[:4] = (0x2001FFFC).to_bytes(4, "little")
        return bytes(d)

    import tempfile
    tmpdir = tempfile.TemporaryDirectory(prefix="rfoundry-f4stub-")
    tmp = tmpdir.name

    # DM-1701: the application in sectors 3-9; codec sectors 10 and 11 and the bootloader never touched
    f = stock(5)
    fake = FakeF4(f)
    r = F4Radio(fake, log=quiet)
    r.hello()
    check(r.board is None and r.record == b"", "hello: a fresh stub is unconfigured")
    r.configure("dm1701")
    check(r.flash_kb == 1024 and r.adopted, "hello parsed")
    segs = [(APP_BASE, app(300000, 3))]
    nw, nk = r.write_image("dm1701", segs, backup_dir=tmp)
    fl = fake.flash
    check(nw == 7 and nk == 0, "dm1701: sectors 3-9 written (%d, %d)" % (nw, nk))
    check(fake.erased[0] == 3 and sorted(fake.erased) == [3, 4, 5, 6, 7, 8, 9],
          "dm1701: sector 3 erased first, only owned sectors %s" % fake.erased)
    check(bytes(fl[:0xC000]) == boot, "dm1701: bootloader untouched")
    check(bytes(fl[0xC0000:]) == bytes(f[0xC0000:]), "dm1701: codec sectors untouched")
    check(bytes(fl[0xC000:0xC000 + 300000]) == segs[0][1], "dm1701: application in place")
    check(bytes(fl[0xC000 + 300000:0xC0000]) == b"\xff" * (0xC0000 - 0xC000 - 300000), "dm1701: the old tail is cleared")
    fake.erased = []
    nw, nk = r.write_image("dm1701", segs, backup_dir=tmp)
    check(nw == 0 and nk == 7 and fake.erased == [], "dm1701: the same image again writes nothing")

    # ERASE: the sector in one byte up to 255, in two past it (a GD32F30x part of 3 MB: 768 sectors)
    sent = []
    g = F4Radio(FakeF4(stock(5)), log=quiet)
    g.target = "gd32f30x"
    g.request = lambda op, payload=b"", **kw: sent.append((op, bytes(payload)))
    g.guard = lambda *a: None
    g.flash_kb = 3072
    check(len(g.sectors()) == 768 and g.sectors()[-1][1] == 0x082FF000, "gd32f30x: 768 sectors on a 3 MB part")
    g.erase(255)
    g.erase(600)
    magic = (0x47445342).to_bytes(4, "big")
    check(sent == [(OP_ERASE, bytes([255]) + magic), (OP_ERASE, bytes([0x02, 0x58]) + magic)],
          "erase: one byte for 255, two for 600 (%r)" % sent)
    segs2 = [(APP_BASE, app(300000, 3)[:200000] + app(100000, 9))]
    fake.erased = []
    nw, _ = r.write_image("dm1701", segs2, backup_dir=tmp)
    check(sorted(fake.erased) == [3, 5, 6] and nw == 3, "dm1701: only changed sectors (plus 3) %s" % fake.erased)

    # A build merged with the codec (load_segments splits it): sectors 10 and 11 written whole, too
    merged = bytearray(b"\xff" * (0x100000 - 0xC000))
    merged[:300000] = app(300000, 3)
    merged[0xD19F0 - 0xC000:0xD19F0 - 0xC000 + 0x12082] = app(0x12082, 13)
    merged[0xE3A74 - 0xC000:0xE3A74 - 0xC000 + 0x1021C] = app(0x1021C, 17)
    merged[0xFFF80 - 0xC000:] = app(0x80, 19)
    mp = os.path.join(tmp, "rfoundry_dm1701_codec.bin")
    open(mp, "wb").write(merged)
    msegs = load_segments(mp, "dm1701")
    check([(a, len(d)) for a, d in msegs] == [(APP_BASE, 300000), (0x080C0000, 0x40000)], "merged image split in two")
    fake.erased = []
    nw, _ = r.write_image("dm1701", msegs, backup_dir=tmp)
    check(sorted(fake.erased) == [3, 5, 6, 10, 11], "merged image: the codec sectors written too %s" % fake.erased)
    check(bytes(fake.flash[0xC000:]) == bytes(merged), "merged image in place")
    pp = os.path.join(tmp, "plain.bin")
    open(pp, "wb").write(app(5000, 3))
    check(load_segments(pp, "md380") == [(APP_BASE, app(5000, 3))], "md380: a plain image is one segment")

    # An image into the codec sectors that is not a whole merged image, and a bad vector table, are refused before
    # anything is erased
    fake.erased = []
    for bad, what in (([(APP_BASE, app(0xB8000, 3))], "reaches the codec sectors"),
                      ([(APP_BASE, app(5000, 3)), (0x080C0000, app(0x1000, 3))], "part of the codec sectors"),
                      ([(APP_BASE, b"\x00" * 64)], "no stack pointer"),
                      ([(0x08004000, app(64, 3))], "bootloader")):
        try:
            r.write_image("dm1701", bad, backup_dir=tmp)
            check(False, "refused: " + what)
        except F4Error:
            check(fake.erased == [], "refused before erasing: " + what)
    short = os.path.join(tmp, "short_codec.bin")
    open(short, "wb").write(bytes(merged[:-0x1000]))
    try:
        load_segments(short, "dm1701")
        check(False, "an image ending inside the codec sectors refused")
    except F4Error:
        check(True, "an image ending inside the codec sectors refused")

    # Interrupted after a few programs: the first word is still erased, so the bootloader stays in DFU
    f = stock(7)
    fake = FakeF4(f, fail_after=10)
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    try:
        r.write_image("dm1701", segs, backup_dir=tmp)
        check(False, "interrupted write raises")
    except UncommittedError as e:
        check(isinstance(e.__cause__, OSError) and "DFU" in str(e) and "--attach --board dm1701" in str(e)
              and "rfoundry flash" in str(e), "interrupted: the error says DFU and how to finish (%s)" % e)
    check(fake.w(APP_BASE) == 0xFFFFFFFF, "interrupted: the application is not committed (DFU on the next start)")
    check(bytes(fake.flash[:0xC000]) == boot, "interrupted: bootloader untouched")
    fake.fail_after = None
    nw, _ = r.write_image("dm1701", segs, backup_dir=tmp)

    # The commit word sent, its reply lost and the link gone: the word is in, and the error says it may be
    probe = FakeF4(stock(7))
    r = F4Radio(probe, log=quiet)
    r.hello()
    r.configure("dm1701")
    r.write_image("dm1701", segs, backup_dir=tmp)
    fake = FakeF4(stock(7))
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    fake.lose = {OP_PROGRAM: [probe.programs]}
    fake.fail_after = probe.programs
    try:
        r.write_image("dm1701", segs, backup_dir=tmp)
        check(False, "link lost at the commit: raises")
    except UncommittedError as e:
        check("may already be written" in str(e) and fake.w(APP_BASE) != 0xFFFFFFFF,
              "link lost at the commit: the word is in and the error says it may be (%s)" % e)
    check(isinstance(failure_cause(OSError("x"), fake), OSError), "a plain failure is its own cause")
    stall = type("SerialTimeoutException", (OSError,), {})("Write timeout")
    check("stopped taking data" in str(failure_cause(stall, fake)), "a stalled write keeps the cable advice")
    check(bytes(fake.flash[0xC000:0xC000 + 300000]) == segs[0][1], "a second run completes the install")

    # A reply lost on the way (the stub did the request): the sector is erased and written once more, and the install
    # completes. Seen on a radio: the first PROGRAM after an erase went unanswered, twice in a row, then a third run
    # went through. The lost reply to the commit word: written, the CRC says so. Two in one sector: the error stands
    for op, nth, what in ((OP_PROGRAM, [1], "a program"), (OP_ERASE, [2], "an erase"), (OP_PROGRAM, [5], "a later program")):
        fake = FakeF4(stock(7))
        r = F4Radio(fake, log=quiet)
        r.hello()
        r.configure("dm1701")
        fake.lose = {op: nth}
        fake.seen = {}
        try:
            r.write_image("dm1701", segs, backup_dir=tmp)
            check(bytes(fake.flash[0xC000:0xC000 + 300000]) == segs[0][1] and fake.w(APP_BASE) != 0xFFFFFFFF,
                  "the reply to %s lost: the install completes" % what)
        except F4Error as e:
            check(False, "the reply to %s lost: the install completes (%s)" % (what, e))
    fake = FakeF4(stock(7))
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    fake.seen = {}
    r.write_image("dm1701", segs, backup_dir=tmp)       # the count of programs, the commit word's the last
    commit_at = fake.seen[OP_PROGRAM]
    fake = FakeF4(stock(7))
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    fake.seen = {}
    fake.lose = {OP_PROGRAM: [commit_at]}
    try:
        r.write_image("dm1701", segs, backup_dir=tmp)
        check(bytes(fake.flash[0xC000:0xC000 + 300000]) == segs[0][1], "the commit word's reply lost: committed")
    except F4Error as e:
        check(False, "the commit word's reply lost: committed (%s)" % e)
    fake = FakeF4(stock(7))
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    fake.seen = {}
    fake.lose = {OP_PROGRAM: [1, 2]}
    try:
        r.write_image("dm1701", segs, backup_dir=tmp)
        check(False, "two lost replies in one sector: the error stands")
    except UncommittedError as e:
        check("DFU" in str(e) and fake.w(APP_BASE) == 0xFFFFFFFF, "two lost replies in one sector: uncommitted, said")

    # MD-380: sectors 3-10 for the application, the codec sector 11 untouched
    f = stock(13)
    fake = FakeF4(f)
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("md380")
    segs = [(APP_BASE, app(0x080E0000 - APP_BASE, 17))]
    nw, nk = r.write_image("md380", segs, backup_dir=tmp)
    fl = fake.flash
    check(sorted(fake.erased) == [3, 4, 5, 6, 7, 8, 9, 10], "md380: sectors 3-10 %s" % fake.erased)
    check(bytes(fl[0xE0000:]) == bytes(f[0xE0000:]), "md380: codec sector untouched")
    check(bytes(fl[0xC000:0xE0000]) == segs[0][1], "md380: application in place")
    try:
        r.write_image("md380", [(APP_BASE, app(0x080E0000 - APP_BASE + 4, 3))], backup_dir=tmp)
        check(False, "md380: an image into the codec sectors is refused")
    except F4Error:
        pass

    # A codec where an earlier layout put it (its descriptor names windows in sector 8, now the application's): a plain
    # build is refused before anything is erased; a build merged with the codec (the move) is written
    f = stock(14)
    words = [DESC_MAGIC, 1, 0x2032, 0x080E0000, 0x10000, 0, 1, 0x0808FC64, 0xB000, 0] + [0] * 9
    body = struct.pack("<%dI" % len(words), *words)
    body += b"\0" * (DESC_LEN - 4 - len(body))
    f[0xFFF80:0x100000] = body + struct.pack("<I", zlib.crc32(body))
    fake = FakeF4(f)
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("md380")
    try:
        r.write_image("md380", [(APP_BASE, app(0x080E0000 - APP_BASE, 5))], backup_dir=tmp)
        check(False, "md380: a plain build over a codec in sector 8 is refused")
    except F4Error as e:
        check(fake.erased == [] and "sector(s) 8 hold the radio's codec" in str(e),
              "md380: a plain build over a codec in sector 8 refused before any erase (%s)" % e)
    lines = []
    leave_stub(r, argparse.Namespace(port="/dev/ttyACM0"), "md380", log=lines.append)
    check(fake.resets == 1 and fake.erased == []
          and any("stubtool.py /dev/ttyACM0 --attach --board md380 --boot reset" in x for x in lines),
          "md380: after the refusal the radio is reset out of the stub and the command to leave it is shown (%s)" % lines)
    moved = app(0x08100000 - APP_BASE, 6)
    nw, _ = r.write_image("md380", [(APP_BASE, moved[:0xE0000 - 0xC000]), (0x080E0000, moved[0xE0000 - 0xC000:])],
                          backup_dir=tmp)
    check(sorted(fake.erased) == list(range(3, 12)) and bytes(fake.flash[0xC000:]) == moved,
          "md380: a merged build moves the codec (sectors 3-11)")
    nw, _ = r.write_image("md380", [(APP_BASE, app(0x080E0000 - APP_BASE, 7))], backup_dir=tmp)
    check(nw == 8, "md380: no descriptor naming sectors 3-10 any more: a plain build installs (%d)" % nw)

    # A board with other wiring: the MD-380's application sectors, the SPI flash on SPI2 in mode 3 with chip select
    # PB12, and a second chip select on that bus (PD14) held high. A fixture, so the test doesn't need such a board
    check(all(b["id"] != test_board()["id"] for b in BOARDS.values()),
          "the test profile's id 0x%02X is no board's (tools/boards.py STUB_TEST_ID)" % test_board()["id"])
    BOARDS[TEST_BOARD] = test_board()
    rec = config_record(TEST_BOARD)
    check(rec.hex() == "fe010203007a12000800c0000044aa201d1e1f051c3eff00", "test board record %s" % rec.hex())
    check(config_record("dm1701")[2:4] == b"\x01\x00" and config_record("dm1701")[16:24] == bytes(
        [0x13, 0x14, 0x15, 5, 0x37, 0xFF, 0xFF, 0]), "dm1701 board record: SPI1 mode 0, PB3-PB5, PD7")
    real = [bid for bid in BOARDS if bid != TEST_BOARD]
    check(len({BOARDS[bid]["id"] for bid in real}) == len(real) and
          all(config_record(bid)[0] == BOARDS[bid]["id"] for bid in real),
          "every board's record starts with its own stub id %s" % sorted((bid, BOARDS[bid]["id"]) for bid in real))
    f = stock(11)
    fake = FakeF4(f)
    r = F4Radio(fake, log=quiet)
    r.hello()
    try:
        r.write_image(TEST_BOARD, [(APP_BASE, app(5000, 3))], backup_dir=tmp)
        check(False, "spi2test: no write before the board record")
    except F4Error:
        check(fake.erased == [] and fake.configs == 0, "spi2test: refused by the tool before anything is sent")
    r.configure(TEST_BOARD)
    check(r.board == TEST_BOARD and r.record == rec and fake.record == rec, "spi2test: configured, the echo checked")
    segs = [(APP_BASE, app(400000, 7))]
    nw, nk = r.write_image(TEST_BOARD, segs, backup_dir=tmp)
    check(sorted(fake.erased) == [3, 4, 5, 6, 7] and bytes(fake.flash[0x80000:]) == bytes(f[0x80000:]),
          "spi2test: sectors 3-7 written, the codec sectors 8-11 untouched %s" % fake.erased)
    check(bytes(fake.flash[0xC000:0xC000 + 400000]) == segs[0][1], "spi2test: application in place")
    try:
        r.write_image("dm1701", segs, backup_dir=tmp)
        check(False, "a stub configured for the SPI2 test board is not used for a DM-1701 image")
    except F4Error:
        pass
    r.configure(TEST_BOARD)
    check(fake.configs == 1, "the same record twice is sent once")
    r2 = F4Radio(fake, log=quiet)          # --attach without --board: the stub's own record says which radio
    r2.hello()
    check(r2.board == TEST_BOARD, "attach: the configured board read back from HELLO")
    mp = os.path.join(tmp, "rfoundry_spi2test_codec.bin")
    merged = bytearray(b"\xff" * (0x100000 - 0xC000))
    merged[:400000] = app(400000, 7)
    merged[0xE0000 - 0xC000:0xE0000 - 0xC000 + 0x9000] = app(0x9000, 5)
    open(mp, "wb").write(merged)
    check([(a, len(d)) for a, d in load_segments(mp, TEST_BOARD)] == [(APP_BASE, 400000), (0x08080000, 0x80000)],
          "spi2test: a merged image splits at sector 8")

    # A stub that answers CONFIG but doesn't echo the record: nothing written
    fake = FakeF4(stock(11))
    fake.handle_orig = fake.handle
    fake.handle = lambda op, p: (fake.frame(OK) if op == OP_CONFIG else fake.handle_orig(op, p))
    r = F4Radio(fake, log=quiet)
    r.hello()
    try:
        r.configure(TEST_BOARD)
        check(False, "a missing echo is refused")
    except F4Error:
        check(r.board is None, "a missing echo leaves the tool unconfigured")

    # A protocol 2 stub (attached from an older run): the wiring built in, so not the SPI2 test board
    fake = FakeF4(stock(11), version=2)
    r = F4Radio(fake, log=quiet)
    r.hello()
    try:
        r.configure(TEST_BOARD)
        check(False, "a protocol 2 stub is refused for the SPI2 test board")
    except F4Error:
        pass
    r.configure("md380")
    nw, _ = r.write_image("md380", [(APP_BASE, app(5000, 3))], backup_dir=tmp)
    check(nw == 8 and fake.configs == 0, "a protocol 2 stub still installs on the MD-380 (%d)" % nw)
    # Protocol 3 (the image header and the IWDG feed, no CONFIG yet) is treated the same way
    r = F4Radio(FakeF4(stock(11), version=3), log=quiet)
    r.hello()
    try:
        r.configure(TEST_BOARD)
        check(False, "a protocol 3 stub is refused for the SPI2 test board")
    except F4Error:
        pass
    del BOARDS[TEST_BOARD]

    # A sector shared with other data (no radio has one since the codec moved; the rule stays): the bytes after the
    # owned range are read back and kept, and the sector saved first
    BOARDS["shared"] = dict(BOARDS["md380"], id=99, name="test", names=(), owned=[(0x0800C000, 0x08050C44)], codec=None)
    try:
        f = stock(13)
        fake = FakeF4(f)
        r = F4Radio(fake, log=quiet)
        r.hello()
        r.configure("shared")
        segs = [(APP_BASE, app(0x08050C44 - APP_BASE - 1000, 17))]
        r.write_image("shared", segs, backup_dir=tmp)
        fl = fake.flash
        check(sorted(fake.erased) == [3, 4, 5, 6], "shared: sectors 3-6 %s" % fake.erased)
        check(bytes(fl[0x50C44:]) == bytes(f[0x50C44:]), "shared: the bytes after the owned range kept")
        check(bytes(fl[0xC000:0xC000 + len(segs[0][1])]) == segs[0][1], "shared: application in place")
        saved = os.path.join(tmp, "shared_sector6_0x08040000.bin")
        check(os.path.exists(saved) and open(saved, "rb").read() == bytes(f[0x40000:0x60000]), "shared: sector 6 saved first")
    finally:
        del BOARDS["shared"]

    # Reads check every block's CRC
    data = r.read_flash(0x08040000, 0x20000)
    check(data == bytes(fl[0x40000:0x60000]), "read_flash")
    check(r.verify_file(bytes(fl[:0x20000])) == [], "verify_file")
    check(board_for("DM-1701") == "dm1701" and board_for("MD-380 VHF") == "md380" and board_for("DM-32UV") is None,
          "board names")
    check(inside_git_tree(os.path.abspath(__file__)), "dumps are refused inside this git tree")

    # The SPI flash: a backup read back, a changed copy written (only its changed sectors), and a stub without one
    spi = bytearray((i * 13 + (i >> 12)) & 0xFF for i in range(0x100000))
    fake = FakeF4(stock(5), spi=spi)
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    check(r.spi_size == 0x100000 and r.spi_id == "ef4018", "hello: SPI flash size and ID")
    path = os.path.join(tmp, "spi.bin")
    r.dump(path, 0, mem=MEM_SPI)
    check(open(path, "rb").read() == bytes(spi), "SPI flash dump")
    new = bytearray(spi)
    new[0x3000:0x3010] = b"\x00" * 16
    new[0x80000:0x81000] = b"\xff" * BLOCK
    fake.spi_erases = 0
    nw, nk = r.spi_write(bytes(new), 0)
    check(bytes(fake.spi) == bytes(new) and (nw, nk) == (2, 254) and fake.spi_erases == 2,
          "SPI write: only the 2 changed sectors (%d, %d)" % (nw, nk))
    check(r.verify_file(bytes(new), 0, MEM_SPI) == [], "SPI verify")
    fake = FakeF4(stock(5))
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    try:
        r.spi_write(b"\xff" * BLOCK)
        check(False, "no SPI flash: refused")
    except F4Error:
        pass

    # Protected regions (board.toml [[flash.protect]]): the DM-1701's security registers 1-3 are its factory data. A
    # write to a differing register is refused before anything is sent; an SPI flash restore keeps the radio's bytes
    # in a protected range, writing the rest; an install never erases a protected sector, and the primitives check too
    fake = FakeF4(stock(5), spi=spi)
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    sr2, regs = r.sreg_read_all()
    for reg in (1, 3):
        new = bytearray(regs)
        new[(reg - 1) * 256] ^= 0xFF
        try:
            r.sreg_write(bytes(new), tmp)
            check(False, "a protected security register %d: refused" % reg)
        except F4Error as e:
            check("protected region" in str(e) and fake.sreg_writes == [], "a protected security register %d: refused, "
                  "nothing sent (%s)" % (reg, e))
    # Every board whose data flash the stub reaches keeps its calibration in registers 1 and 2
    for name in sorted(b for b in BOARDS if BOARDS[b].get("spi")):
        fake = FakeF4(stock(5), spi=spi)
        r = F4Radio(fake, log=quiet)
        r.hello()
        r.configure(name)
        for reg in (1, 2):
            new = bytearray(regs)
            new[(reg - 1) * 256] ^= 0xFF
            try:
                r.sreg_write(bytes(new), tmp)
                check(False, "%s: the calibration in security register %d: refused" % (name, reg))
            except F4Error as e:
                check("protected region" in str(e) and fake.sreg_writes == [], "%s: the calibration in security register "
                      "%d: refused, nothing sent (%s)" % (name, reg, e))
    fake = FakeF4(stock(5), spi=spi)
    r = F4Radio(fake, log=quiet)
    r.hello()
    r.configure("dm1701")
    keep = BOARDS["dm1701"]["protect"]
    BOARDS["dm1701"]["protect"] = keep + [{"mem": "data", "start": 0x2000, "end": 0x4000, "what": "test (x.md 1)"},
                                          {"mem": "progmem", "start": 0x60000, "end": 0x80000, "what": "test (x.md 1)"}]
    try:
        before = bytes(fake.spi)
        new = bytearray(before)
        new[0x1000:0x5000] = b"\x5a" * 0x4000
        fake.spi_erases = 0
        nw, nk = r.spi_write(bytes(new), 0)
        check(bytes(fake.spi[0x2000:0x4000]) == before[0x2000:0x4000] and bytes(fake.spi[0x1000:0x2000]) == new[0x1000:0x2000]
              and bytes(fake.spi[0x4000:0x5000]) == new[0x4000:0x5000] and (nw, fake.spi_erases) == (2, 2),
              "SPI restore: the protected sectors carved out, the rest written (%d, %d)" % (nw, nk))
        for what, call in (("an SPI sector erase", lambda: r.spi_erase(0x3000)),
                           ("an internal sector erase", lambda: r.erase(7)),
                           ("an internal program", lambda: r.program(0x08060000, b"\0" * 4))):
            try:
                call()
                check(False, "%s in a protected region: refused" % what)
            except F4Error as e:
                check("protected region" in str(e), "%s in a protected region: refused" % what)
        erased = list(fake.erased)
        try:
            r.write_image("dm1701", [(APP_BASE, app(0x80000 - 0xC000, 23))], backup_dir=tmp)
            check(False, "an install over a protected sector: refused")
        except F4Error as e:
            check("protected region" in str(e) and fake.erased == erased, "an install over a protected sector: "
                  "refused before the first erase")
    finally:
        BOARDS["dm1701"]["protect"] = keep

    # The security registers: read with CRC, written only where they differ (the old content saved first), a locked
    # register refused by the tool before anything is sent and by the stub when asked anyway. On a board without
    # protected registers (the DM-1701's own are protected)
    BOARDS["dm1701"]["protect"] = []
    fake = FakeF4(stock(5), spi=spi)
    r = F4Radio(fake, log=quiet)
    r.hello()
    try:
        r.sreg_write(b"\xff" * 768, tmp)
        check(False, "security registers: no write before the board record")
    except F4Error:
        check(fake.sreg_writes == [], "security registers: no write before the board record")
    r.configure("dm1701")
    check(r.sr2() == 0x02 and r.sreg_locks(r.sr2()) == [False] * 3, "security registers: status register 2, no locks")
    sr2, regs = r.sreg_read_all()
    check(regs == b"".join(bytes(x) for x in fake.sregs) and len(regs) == 768, "security registers read")
    fake.crc_flips = 1
    check(r.sreg_read(2)[1] == bytes(fake.sregs[1]), "security register read again after a CRC mismatch")
    new = bytearray(regs)
    new[256 + 0x10] ^= 0xFF
    check(r.sreg_write(bytes(new), tmp) == [2] and fake.sreg_writes == [2] and bytes(fake.sregs[1]) == new[256:512],
          "security registers: only register 2 written %s" % fake.sreg_writes)
    saved = [f for f in os.listdir(tmp) if f.startswith("dm1701_secreg_")]
    check(len(saved) == 1 and open(os.path.join(tmp, saved[0]), "rb").read() == regs, "the old registers saved first")
    check(r.sreg_write(bytes(new), tmp) == [] and fake.sreg_writes == [2], "the same registers again: nothing written")
    fake.sr2 |= SR2_LB1 << 2                # LB3: register 3 locked for good
    check(r.sreg_locks(r.sr2()) == [False, False, True], "LB3 read as register 3 locked")
    new2 = bytearray(new)
    new2[0] ^= 0xFF
    new2[512] ^= 0xFF
    try:
        r.sreg_write(bytes(new2), tmp)
        check(False, "a locked register to write: refused")
    except F4Error:
        check(fake.sreg_writes == [2] and bytes(fake.sregs[0]) == new[:256], "a locked register: refused, nothing sent")
    try:
        r.request(OP_SWRITE, bytes([3]) + MAGIC.to_bytes(4, "big") + bytes(256), retries=0)
        check(False, "the stub refuses a locked register")
    except stubtool.DumpError as e:
        check("status 0x0F" in str(e) and bytes(fake.sregs[2]) == new[512:], "the stub refuses a locked register")
    check(r.sreg_write(bytes(new2[:512]) + bytes(new[512:]), tmp) == [1], "an unlocked register still written")
    for bad in (b"\xff" * 767, b"\xff" * 1024):
        try:
            r.sreg_write(bad, tmp)
            check(False, "security registers: %d bytes refused" % len(bad))
        except F4Error:
            pass
    fake.jedec = bytes([0xC2, 0x20, 0x18])  # another maker: its 0x35 / 0x48 mean other things
    r.hello()
    try:
        r.sr2()
        check(False, "a non-Winbond SPI flash: refused")
    except F4Error:
        check(True, "")
    r = F4Radio(FakeF4(stock(5), spi=spi, version=4), log=quiet)
    r.hello()
    r.configure("dm1701")
    try:
        r.sreg_read_all()
        check(False, "a protocol 4 stub has no security register ops")
    except F4Error:
        pass
    BOARDS["dm1701"]["protect"] = keep
    import contextlib
    import io
    sp = os.path.join(tmp, "secreg.bin")
    open(sp, "wb").write(bytes(new))
    for args, what in ((["X", "--write-secreg", sp], "no --confirm-secreg"),
                       (["X", "--write-secreg", pp, "--confirm-secreg"], "a file that is not 768 bytes"),
                       (["X", "--board", sorted(stubtool.C7_BOARDS)[0], "--secreg", sp], "an HR_C7000 board")):
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                stubtool.main(args)
            check(False, "stubtool refuses --write-secreg with %s" % what)
        except SystemExit as e:
            check(e.code == 2, "stubtool refuses %s before opening the port" % what)

    check(len(stub_image()) > 4096 and stub_image()[:4] != b"\xff" * 4, "the embedded stub decodes and checks")

    # Entering the stub from a running RadioFoundry: the debug link reports the SRAM base and the 8 KB staging buffer
    # (docs/spec/debuglink.md 3.18). The HR_C7000 image check must not reject the STM32F4 stub, and the reverse.
    top = stub_stack_top(stub_image())
    check(top == RUN_ADDR + SRAM_SIZE, "the embedded stub's entry code loads the stack top 0x%X" % (top or 0))
    rfoundry = stubtool.FakeRFoundry((RUN_ADDR, 8192))
    r = F4Radio(rfoundry, log=quiet)
    r.attach = lambda: None
    try:
        r.rfoundry_enter(stub_image(), RUN_ADDR, board="dm1701")
    except stubtool.DumpError as e:
        check(False, "rfoundry_enter refused the embedded STM32F4 stub: %s" % e)
    check(rfoundry.entered and bytes(rfoundry.mem[:len(stub_image())]) == stub_image(), "rfoundry_enter sends the embedded STM32F4 stub")
    c7 = stubtool.rfoundry_stubs()[0x17000][1]
    noise = bytes((i * 37 + 11) & 0xFF for i in range(4096))
    fake_top = stub_image()[:8] + (RUN_ADDR + 0x100).to_bytes(4, "little") + stub_image()[12:]
    for what, img, span in (("an HR_C7000 stub", c7, (RUN_ADDR, 8192)), ("a file that is not a stub", noise, (RUN_ADDR, 8192)),
                            ("the stub on a span that is not the SRAM base", stub_image(), (0x2001C000, 8192)),
                            ("a stub whose stack is inside its own image", fake_top, (RUN_ADDR, 8192))):
        rfoundry = stubtool.FakeRFoundry(span)
        r = F4Radio(rfoundry, log=quiet)
        r.attach = lambda: None
        try:
            r.rfoundry_enter(img, RUN_ADDR, board="dm1701")
            check(False, "STM32F4 rfoundry_enter refuses %s" % what)
        except stubtool.DumpError:
            check(not rfoundry.entered and rfoundry.total is None, "STM32F4 rfoundry_enter refuses %s before BEGIN" % what)
    rfoundry = stubtool.FakeRFoundry((0x17000, 0x18000))
    r = stubtool.Radio(rfoundry, log=quiet)
    r.attach = lambda: None
    try:
        r.rfoundry_enter(stub_image())
        check(False, "the HR_C7000 path refuses the STM32F4 stub")
    except stubtool.DumpError:
        check(rfoundry.total is None, "the HR_C7000 path refuses the STM32F4 stub before BEGIN")

    # Finding the stub's port again: it came back as ttyACM1 while ttyACM0 is still held, or not at all
    ID = STUB_USB_ID
    old = PortInfo("/dev/ttyACM0", ID[0], ID[1], "00000000010C", "1-1.3")
    new1 = PortInfo("/dev/ttyACM1", ID[0], ID[1], "00000000010C", "1-1.3")
    other = PortInfo("/dev/ttyACM2", ID[0], ID[1], "00000000010C", "1-1.5")
    ftdi = PortInfo("/dev/ttyUSB0", 0x0403, 0x6001, "A50285BI", "1-1.4")
    check(pick_port([new1, ftdi], old) is new1, "port: the same USB ID, the only one")
    check(pick_port([new1, other], old) is new1, "port: the same USB location wins over a second radio")
    check(pick_port([other, ftdi], old) is None, "port: a look-alike on another USB port is a different radio")
    check(pick_port([other, ftdi], PortInfo("/dev/ttyACM0", ID[0], ID[1], None, None)) is other,
          "port: the lone look-alike when the location is unknown")
    check(pick_port([new1, other], None) is None, "port: two look-alikes and no identity: none")
    check(pick_port([other, PortInfo("/dev/ttyACM3", ID[0], ID[1], "00000000010C", "1-1.6")],
                    PortInfo("/dev/ttyACM0", ID[0], ID[1], "00000000010C", "1-1.3")) is None,
          "port: two other radios with the same serial number are not guessed")
    check(pick_port([old, ftdi], old) is None, "port: the original itself is not a look-alike")

    class Clock:
        t = 0.0

        def __call__(self):
            return Clock.t

    class FakeSerial:
        opened = []

        @staticmethod
        def serial_for_url(path, baud, timeout):
            FakeSerial.opened.append(path)

    clock = Clock()
    pf = PortFollower(FakeSerial, "/dev/ttyACM0", ports=lambda: [old, ftdi], clock=clock, log=quiet)
    check(pf.orig is old, "follower: knows the port it started on")
    pf.ports = lambda: [new1, ftdi]
    for _ in range(4):
        pf()
        Clock.t += 1.0
    check(FakeSerial.opened == ["/dev/ttyACM0"] * 4, "follower: the original name only for the first 10 s")
    Clock.t = 10.0
    FakeSerial.opened.clear()
    for _ in range(4):
        pf()
    check("/dev/ttyACM1" in FakeSerial.opened and "/dev/ttyACM0" in FakeSerial.opened,
          "follower: after 10 s it alternates between the original and the look-alike (%s)" % FakeSerial.opened)

    # ESCAPE (version 7): the model escapes 0xFE / 0xFF after it, HELLO is plain again; version 6 answers bad op
    req = lambda op, p: bytes([0x02, op, len(p) >> 8, len(p) & 0xFF, stubtool.sum8(p), 0x03]) + p
    fe = FakeF4(b"\xff" * 0x100000)
    fe.write(req(OP_ESCAPE, b"\x01"))
    check(fe.read(64) == bytes([0x02, OK, 0, 0, 0, 0x03]) and fe.escape, "ESCAPE: a plain OK, then on")
    fe.write(req(OP_PEEK, (FLASH_BASE + 0x80000).to_bytes(4, "big") + (4).to_bytes(2, "big")))
    check(fe.read(64) == bytes([0x02, OK, 0, 4, 0xFC, 0x03]) + bytes([0xFE, 0x01] * 4),
          "ESCAPE: an erased PEEK has no 0xFF on the wire")
    fe.write(req(OP_HELLO, b""))
    check(fe.read(4) == bytes([0x02, OK, 0, 26]) and not fe.escape, "HELLO turns ESCAPE off and answers plain")
    f6 = FakeF4(b"\xff" * 0x100000, version=6)
    f6.write(req(OP_ESCAPE, b"\x01"))
    check(f6.read(64)[1:2] == bytes([BADOP]) and not f6.escape, "version 6: no ESCAPE")
    # The GD32F30x and AT32F43x stubs (stub/gd32f30x, stub/at32f43x): their numbers match the headers, the embedded
    # image is that target's, and an install on a board of that target commits the sector at the board's application
    # base. The board: any registry board whose platform builds that stub (none: these checks are skipped)
    for gkey, gpfx, gsector, other in (("gd32f30x", "GD32", GD32_SECTOR, "at32f43x"),
                                       ("at32f43x", "AT32", AT32_SECTOR, "gd32f30x")):
        gt = TARGETS[gkey]
        if hdr_src is not None:
            try:
                gd_src = open(os.path.join(root, gt.stub_dir, gt.key[:2] + "32stub_header.h")).read() + open(
                    os.path.join(root, gt.stub_dir, gt.key[:2] + "32stub.h")).read()
            except OSError:
                gd_src = ""
            gdefs = dict((m.group(1), int(m.group(2), 0)) for m in
                         re.finditer(r"#define\s+(" + gpfx + r"\w+)\s+\(?(0x[0-9A-Fa-f]+|\d+)u", gd_src))
            names = (("STUB_HDR_OFFSET", HDR_OFFSET), ("STUB_HDR_MAGIC", gt.hdr_magic), ("STUB_HDR_LAYOUT", HDR_LAYOUT),
                     ("STUB_HDR_SIZE", HDR_SIZE), ("STUB_VERSION", gt.version),
                     ("STUB_FLAG_FEEDS_" + gt.watchdog, HDR_FLAG_FEEDS), ("STUB_RUN_ADDR", gt.run),
                     ("STUB_MAGIC", gt.magic), ("_SECTOR_SIZE", gsector), ("_REC_LEN", gt.rec_len),
                     ("_REC_LAYOUT", REC_LAYOUT))
            for name, mine in ((gpfx + n, v) for n, v in names):
                check(gdefs.get(name) == mine, "f4stub.py's %s matches the %s stub's headers (%r, %r)" % (
                    name, gt.label, mine, gdefs.get(name)))
            check('"%s"' % gt.hello.decode() in gd_src, "the %s stub's HELLO name is %s" % (gt.label, gt.hello))
        gimg = stub_image(gt.key)
        gh = stub_header(gimg)
        check(gh is not None and gh["target"] == gt.key and gh["feeds"] and not gh["feeds_iwdg"],
              "the embedded %s stub has its header and feeds the %s (%r)" % (gt.label, gt.watchdog, gh))
        check(image_target(stub_image()) == "stm32f4" and image_target(gimg) == gt.key, "images name their target")
        check(stub_stack_top(gimg) == gt.run + gt.ram if hdr_src is not None else stub_stack_top(gimg) is not None,
              "the %s entry code loads the stack top (0x%X)" % (gt.label, stub_stack_top(gimg) or 0))
        check_stub_fits(gimg, gt.run, 8192, gt.key)
        for img, load, tgt, what in ((gimg, RUN_ADDR, "stm32f4", "the %s image offered to an STM32F4 radio" % gt.label),
                                     (stub_image(), RUN_ADDR, gt.key, "the STM32F4 image offered to a %s radio" % gt.label),
                                     (stub_image(other), gt.run, gt.key, "the %s image offered to a %s radio" % (
                                         TARGETS[other].label, gt.label)),
                                     (gimg, gt.run + 0x1000, gt.key, "the %s image at another span" % gt.label)):
            try:
                check_stub_fits(img, load, 8192, tgt)
                check(False, "%s: refused" % what)
            except F4Error:
                pass
        check(gt.label in describe_stub(gimg) and gt.watchdog in describe_stub(gimg), describe_stub(gimg))
        gboards = sorted(k for k, b in BOARDS.items() if b["target"] == gt.key)
        if gboards:
            gb = gboards[0]
            B = BOARDS[gb]
            base = B["boot_end"]
            end = B["owned"][-1][1]
            gboot = bytes((i * 11 + 5) & 0xFF for i in range(base - FLASH_BASE))
            above = bytes((i * 13 + 1) & 0xFF for i in range(0x100000 - (end - FLASH_BASE)))

            def gstock():
                g = bytearray((i * 3 + 7) & 0xFF for i in range(0x100000))
                g[:len(gboot)] = gboot
                g[end - FLASH_BASE:] = above
                return g

            gf = FakeF4(gstock(), target=gt.key)
            r = F4Radio(gf, log=quiet)
            r.hello()
            check(r.target == gt.key and r.version == gt.version and r.board is None,
                  "%s: the %s stub answers, unconfigured" % (gb, gt.label))
            r.configure(gb)
            check(r.board == gb and r.app_base == base and r.record == record(B), "%s: configured, echo checked" % gb)
            image = app(300000, 3)
            nw, nk = r.write_image(gb, [(base, image)], backup_dir=tmp)
            first = sector_of(gt.sectors(1024), base)[0]
            nsec = (end - base) // gsector
            check(gf.erased[0] == first and sorted(gf.erased) == list(range(first, first + nsec)),
                  "%s: the commit sector %d erased first, only owned sectors (%d erased)" % (gb, first, len(gf.erased)))
            check(nw == nsec and nk == 0, "%s: %d sectors written (%d, %d)" % (gb, nsec, nw, nk))
            o = base - FLASH_BASE
            check(bytes(gf.flash[:o]) == gboot, "%s: bootloader untouched" % gb)
            check(bytes(gf.flash[end - FLASH_BASE:]) == above, "%s: the flash after the application untouched" % gb)
            check(bytes(gf.flash[o:o + len(image)]) == image and gf.flash[o + len(image):end - FLASH_BASE] ==
                  b"\xff" * (end - FLASH_BASE - o - len(image)), "%s: the image in place, the rest erased" % gb)
            nw, nk = r.write_image(gb, [(base, image)], backup_dir=tmp)
            check(nw == 0, "%s: the same image again writes nothing (%d)" % (gb, nw))
            # an interrupted install leaves the application uncommitted
            gf = FakeF4(gstock(), target=gt.key, fail_after=3)
            r = F4Radio(gf, log=quiet)
            r.hello()
            r.configure(gb)
            try:
                r.write_image(gb, [(base, app(200000, 9))], backup_dir=tmp)
                check(False, "%s: a pulled cable fails the install" % gb)
            except (OSError, F4Error, stubtool.DumpError):
                pass
            check(gf.w(base) == 0xFFFFFFFF, "%s: interrupted: the application is not committed" % gb)
            gf.fail_after = None            # the cable back in
            check(r.install_started and not r.committed(gb), "%s: interrupted: committed() says so" % gb)
            ns = lambda **kw: argparse.Namespace(**dict(dict(
                board=gb, retries=0, rfoundry_enter=False, write_app=None, peek=None, verify_progmem=None,
                progmem=None, q128=None, verify_q128=None, write_q128=None, secreg=None, write_secreg=None,
                boot="reset", force=False, backup_dir=tmp), **kw))
            try:
                run(ns(), gf, None, log=quiet)
                check(False, "%s: --boot reset refused while the application is not committed" % gb)
            except F4Error as e:
                check(gf.resets == 0 and "not committed" in str(e),
                      "%s: --boot reset refused while the application is not committed" % gb)
            run(ns(force=True), gf, None, log=quiet)
            check(gf.resets == 1, "%s: --force resets anyway" % gb)
            r.write_image(gb, [(base, app(200000, 9))], backup_dir=tmp)
            check(r.committed(gb), "%s: a second run commits the application" % gb)
            run(ns(), gf, None, log=quiet)
            check(gf.resets == 2, "%s: --boot reset once committed" % gb)
            # the bootloader's sectors: the protect list refuses them before the stub sees the request
            gf = FakeF4(gstock(), target=gt.key)
            r = F4Radio(gf, log=quiet)
            r.hello()
            r.configure(gb)
            try:
                r.erase(0)
                check(False, "%s: erasing the bootloader refused" % gb)
            except F4Error as e:
                check(gf.erased == [] and ("protected" in str(e) or not B["protect"]),
                      "%s: erasing the bootloader refused by the protect list (%s)" % (gb, e))
            # a board of the other target is refused by this stub, and the other way round
            try:
                r.configure("dm1701")
                check(False, "a %s stub refuses an STM32F4 board" % gt.label)
            except F4Error:
                pass
            f = FakeF4(stock(5))
            r = F4Radio(f, log=quiet)
            r.hello()
            try:
                r.configure(gb)
                check(False, "an STM32F4 stub refuses the %s" % gb)
            except F4Error:
                pass
            r = F4Radio(FakeF4(gstock(), target=gt.key), log=quiet, target="stm32f4")
            try:
                r.hello()
                check(False, "a %s stub answering where the STM32F4 one was sent is refused" % gt.label)
            except F4Error:
                pass

    tmpdir.cleanup()
    print("f4stub self-test %s (%d failure%s)" % ("PASSED" if not fails else "FAILED", len(fails),
                                                  "" if len(fails) == 1 else "s"))
    return 0 if not fails else 1


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        sys.exit(self_test())
    if len(sys.argv) == 3 and sys.argv[1] == "--embed":
        embed(sys.argv[2])
        sys.exit(0)
    if len(sys.argv) == 3 and sys.argv[1] == "--check-embedded":
        built = open(sys.argv[2], "rb").read()
        key = image_target(built)
        if key is None:
            print("%s is not a stub build of a known target" % sys.argv[2])
            sys.exit(1)
        same = bool(embedded(key)[1]) and built == stub_image(key)
        print("the embedded %s stub %s %s" % (TARGETS[key].label, "matches" if same else "differs from", sys.argv[2]))
        sys.exit(0 if same else 1)
    print(__doc__)
    sys.exit(2)
