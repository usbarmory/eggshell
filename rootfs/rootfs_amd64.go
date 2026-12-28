// Copyright (c) The eggshell Authors. All Rights Reserved.
//
// Use of this source code is governed by the license
// that can be found in the LICENSE file.

//go:build !disk

package rootfs

import _ "embed"

//go:embed amd64.tar
var Archive []byte
