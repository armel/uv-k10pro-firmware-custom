#!/usr/bin/env python3
# Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
# HF app: no asset data, the header only carries the app tag.
import os,sys
sys.dont_write_bytecode=True
sys.path.insert(0,os.path.join(os.path.dirname(__file__),'..'))
from app_assets import Assets
a=Assets('HF');a.const('HF_DUMMY',0);a.main()
