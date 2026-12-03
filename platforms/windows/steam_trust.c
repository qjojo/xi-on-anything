/* Check Windows Authenticode policy before accepting a pinned Valve signer. */
#if defined(_WIN32) && !defined(FFXI_UWP)
#define WIN32_LEAN_AND_MEAN
#include "steam_trust.h"
#include "steam_publishers.h"
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <stdio.h>
#include <string.h>

static int approved_signer(HANDLE state)
{
	CRYPT_PROVIDER_DATA *provider = WTHelperProvDataFromStateData(state);
	CRYPT_PROVIDER_SGNR *signer =
		provider ?
			WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) :
			NULL;
	unsigned char digest[32];
	DWORD size = sizeof digest;
	char hex[65];

	if (!signer || signer->dwError || !signer->csCertChain ||
	    !signer->pasCertChain || !signer->pasCertChain[0].pCert ||
	    !CertGetCertificateContextProperty(signer->pasCertChain[0].pCert,
					       CERT_SHA256_HASH_PROP_ID, digest,
					       &size) ||
	    size != sizeof digest)
		return 0;
	for (unsigned int i = 0; i < sizeof digest; i++)
		snprintf(hex + i * 2, 3, "%02x", digest[i]);
	for (unsigned int i = 0;
	     i < sizeof steam_publishers / sizeof *steam_publishers; i++)
		if (!strcmp(hex, steam_publishers[i]))
			return 1;
	return 0;
}

int steam_trust_file(HANDLE file, const wchar_t *path)
{
	GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
	WINTRUST_FILE_INFO info = { 0 };
	WINTRUST_DATA trust = { 0 };
	int ok = 0;

	info.cbStruct = sizeof info;
	info.pcwszFilePath = path;
	info.hFile = file;
	trust.cbStruct = sizeof trust;
	trust.dwUIChoice = WTD_UI_NONE;
	trust.dwUnionChoice = WTD_CHOICE_FILE;
	trust.pFile = &info;
	trust.dwStateAction = WTD_STATEACTION_VERIFY;
	/* Network checks are bounded by the helper's startup deadline. */
	trust.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT |
			    WTD_DISABLE_MD2_MD4;
	LONG status =
		WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &policy, &trust);
	if (status == ERROR_SUCCESS) {
		ok = approved_signer(trust.hWVTStateData);
		if (!ok)
			fprintf(stderr,
				"steam: signing certificate is not approved\n");
	} else {
		fprintf(stderr,
			"steam: Authenticode verification failed (0x%08lx)\n",
			(unsigned long)status);
	}
	trust.dwStateAction = WTD_STATEACTION_CLOSE;
	WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &policy, &trust);
	return ok;
}
#endif
