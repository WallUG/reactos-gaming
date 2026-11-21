#define SECURITY_WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <schannel.h>
#include <security.h>
#include <sspi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SP_PROT_TLS1_2_CLIENT
#define SP_PROT_TLS1_2_CLIENT 0x00000800
#endif
#ifndef SP_PROT_TLS1_1_CLIENT
#define SP_PROT_TLS1_1_CLIENT 0x00000200
#endif
#ifndef SECPKG_ATTR_CONNECTION_INFO
#define SECPKG_ATTR_CONNECTION_INFO 0x5a
#endif
#ifndef SECPKG_ATTR_REMOTE_CERT_CONTEXT
#define SECPKG_ATTR_REMOTE_CERT_CONTEXT 0x53
#endif

static const char *proto_name(DWORD p)
{
    switch (p)
    {
        case 0x00000008: return "SSL3";
        case 0x00000080: return "TLS1.0";
        case SP_PROT_TLS1_1_CLIENT: return "TLS1.1";
        case SP_PROT_TLS1_2_CLIENT: return "TLS1.2";
        case 0x00002000: return "TLS1.3";
        default: return "?";
    }
}

static int send_all(SOCKET s, const char *buf, int len)
{
    while (len > 0)
    {
        int n = send(s, buf, len, 0);
        if (n <= 0)
            return 0;
        buf += n;
        len -= n;
    }
    return 1;
}

static int probe(const char *host, const char *port, const char *path, DWORD protocols)
{
    WSADATA wsa;
    struct addrinfo hints, *res = NULL;
    SOCKET s;
    SCHANNEL_CRED cred;
    CredHandle hcred;
    CtxtHandle hctx;
    TimeStamp ts;
    SECURITY_STATUS ss;
    SecBuffer inbufs[2], outbuf, bufs[4];
    SecBufferDesc indesc, outdesc, desc;
    DWORD flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
                  ISC_REQ_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM |
                  ISC_REQ_MANUAL_CRED_VALIDATION;
    DWORD outflags;
    char *buf;
    int used = 0, size = 0x10000, n, first = 1, rounds = 0, have_in = 0;
    SecPkgContext_ConnectionInfo info;
    SecPkgContext_StreamSizes sizes;
    PCCERT_CONTEXT cert = NULL;
    char req[1024];
    long total = 0;
    int status_printed = 0;

    printf("TLSPROBE host=%s port=%s path=%s protocols=0x%lx\n", host, port, path, protocols);
    if (WSAStartup(MAKEWORD(2, 2), &wsa))
    {
        printf("TLSPROBE FAIL WSAStartup\n");
        return 1;
    }
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    n = getaddrinfo(host, port, &hints, &res);
    if (n || !res)
    {
        printf("TLSPROBE FAIL getaddrinfo %d\n", n);
        return 1;
    }
    printf("TLSPROBE addr=%s\n", inet_ntoa(((struct sockaddr_in *)res->ai_addr)->sin_addr));
    s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET || connect(s, res->ai_addr, (int)res->ai_addrlen))
    {
        printf("TLSPROBE FAIL connect %d\n", WSAGetLastError());
        return 1;
    }
    printf("TLSPROBE tcp connected\n");

    memset(&cred, 0, sizeof(cred));
    cred.dwVersion = SCHANNEL_CRED_VERSION;
    cred.grbitEnabledProtocols = protocols;
    cred.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    ss = AcquireCredentialsHandleA(NULL, (SEC_CHAR *)UNISP_NAME_A, SECPKG_CRED_OUTBOUND, NULL, &cred,
                                   NULL, NULL, &hcred, &ts);
    if (ss != SEC_E_OK)
    {
        printf("TLSPROBE FAIL AcquireCredentialsHandle 0x%08lx\n", ss);
        return 1;
    }

    buf = malloc(size);
    for (;;)
    {
        outbuf.BufferType = SECBUFFER_TOKEN;
        outbuf.pvBuffer = NULL;
        outbuf.cbBuffer = 0;
        outdesc.ulVersion = SECBUFFER_VERSION;
        outdesc.cBuffers = 1;
        outdesc.pBuffers = &outbuf;
        if (first)
        {
            ss = InitializeSecurityContextA(&hcred, NULL, (SEC_CHAR *)host, flags, 0, 0, NULL, 0, &hctx,
                                            &outdesc, &outflags, &ts);
            first = 0;
            have_in = 0;
        }
        else
        {
            inbufs[0].BufferType = SECBUFFER_TOKEN;
            inbufs[0].pvBuffer = buf;
            inbufs[0].cbBuffer = used;
            inbufs[1].BufferType = SECBUFFER_EMPTY;
            inbufs[1].pvBuffer = NULL;
            inbufs[1].cbBuffer = 0;
            indesc.ulVersion = SECBUFFER_VERSION;
            indesc.cBuffers = 2;
            indesc.pBuffers = inbufs;
            have_in = 1;
            ss = InitializeSecurityContextA(&hcred, &hctx, (SEC_CHAR *)host, flags, 0, 0, &indesc, 0, NULL,
                                            &outdesc, &outflags, &ts);
        }
        rounds++;
        printf("TLSPROBE isc round %d status 0x%08lx out %lu\n", rounds, ss, outbuf.cbBuffer);
        if (outbuf.cbBuffer && outbuf.pvBuffer)
        {
            if (!send_all(s, outbuf.pvBuffer, outbuf.cbBuffer))
            {
                printf("TLSPROBE FAIL send %d\n", WSAGetLastError());
                return 1;
            }
            FreeContextBuffer(outbuf.pvBuffer);
        }
        if (ss == SEC_E_INCOMPLETE_MESSAGE || ss == SEC_I_CONTINUE_NEEDED)
        {
            if (ss == SEC_I_CONTINUE_NEEDED)
            {
                if (have_in && inbufs[1].BufferType == SECBUFFER_EXTRA && inbufs[1].cbBuffer)
                {
                    memmove(buf, buf + used - inbufs[1].cbBuffer, inbufs[1].cbBuffer);
                    used = inbufs[1].cbBuffer;
                    continue;
                }
                used = 0;
            }
            n = recv(s, buf + used, size - used, 0);
            if (n <= 0)
            {
                printf("TLSPROBE FAIL recv during handshake %d %d\n", n, WSAGetLastError());
                return 1;
            }
            used += n;
            continue;
        }
        if (ss == SEC_E_OK)
        {
            if (have_in && inbufs[1].BufferType == SECBUFFER_EXTRA && inbufs[1].cbBuffer)
            {
                memmove(buf, buf + used - inbufs[1].cbBuffer, inbufs[1].cbBuffer);
                used = inbufs[1].cbBuffer;
            }
            else
                used = 0;
            break;
        }
        printf("TLSPROBE FAIL handshake 0x%08lx\n", ss);
        return 1;
    }
    printf("TLSPROBE handshake OK\n");

    ss = QueryContextAttributesA(&hctx, SECPKG_ATTR_CONNECTION_INFO, &info);
    if (ss == SEC_E_OK)
        printf("TLSPROBE protocol=%s (0x%lx) cipher=0x%x strength=%lu hash=0x%x hashbits=%lu kex=0x%x kexbits=%lu\n",
               proto_name(info.dwProtocol), info.dwProtocol, info.aiCipher, info.dwCipherStrength,
               info.aiHash, info.dwHashStrength, info.aiExch, info.dwExchStrength);
    else
        printf("TLSPROBE connection info 0x%08lx\n", ss);

    ss = QueryContextAttributesA(&hctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert);
    if (ss == SEC_E_OK && cert)
    {
        char name[256];
        CERT_CHAIN_PARA para;
        PCCERT_CHAIN_CONTEXT chain = NULL;
        CertGetNameStringA(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, name, sizeof(name));
        printf("TLSPROBE cert subject=%s\n", name);
        CertGetNameStringA(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, CERT_NAME_ISSUER_FLAG, NULL, name, sizeof(name));
        printf("TLSPROBE cert issuer=%s\n", name);
        memset(&para, 0, sizeof(para));
        para.cbSize = sizeof(para);
        if (CertGetCertificateChain(NULL, cert, NULL, cert->hCertStore, &para, 0, NULL, &chain))
        {
            HTTPSPolicyCallbackData https;
            CERT_CHAIN_POLICY_PARA ppara;
            CERT_CHAIN_POLICY_STATUS pstatus;
            WCHAR whost[256];
            DWORD i;
            MultiByteToWideChar(CP_ACP, 0, host, -1, whost, 256);
            printf("TLSPROBE chain trust error=0x%lx info=0x%lx elements=%lu\n",
                   chain->TrustStatus.dwErrorStatus, chain->TrustStatus.dwInfoStatus,
                   chain->cChain ? chain->rgpChain[0]->cElement : 0);
            for (i = 0; chain->cChain && i < chain->rgpChain[0]->cElement; i++)
            {
                CertGetNameStringA(chain->rgpChain[0]->rgpElement[i]->pCertContext,
                                   CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, name, sizeof(name));
                printf("TLSPROBE chain[%lu]=%s error=0x%lx\n", i, name,
                       chain->rgpChain[0]->rgpElement[i]->TrustStatus.dwErrorStatus);
            }
            memset(&https, 0, sizeof(https));
            https.cbStruct = sizeof(https);
            https.dwAuthType = AUTHTYPE_SERVER;
            https.pwszServerName = whost;
            memset(&ppara, 0, sizeof(ppara));
            ppara.cbSize = sizeof(ppara);
            ppara.pvExtraPolicyPara = &https;
            memset(&pstatus, 0, sizeof(pstatus));
            pstatus.cbSize = sizeof(pstatus);
            if (CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &ppara, &pstatus))
                printf("TLSPROBE ssl policy error=0x%08lx\n", pstatus.dwError);
            else
                printf("TLSPROBE ssl policy call failed %lu\n", GetLastError());
            CertFreeCertificateChain(chain);
        }
        else
            printf("TLSPROBE CertGetCertificateChain failed %lu\n", GetLastError());
        CertFreeCertificateContext(cert);
    }
    else
        printf("TLSPROBE remote cert 0x%08lx\n", ss);

    ss = QueryContextAttributesA(&hctx, SECPKG_ATTR_STREAM_SIZES, &sizes);
    if (ss != SEC_E_OK)
    {
        printf("TLSPROBE FAIL stream sizes 0x%08lx\n", ss);
        return 1;
    }
    n = _snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: tlsprobe\r\nConnection: close\r\n\r\n",
                  path, host);
    {
        char *msg = malloc(sizes.cbHeader + n + sizes.cbTrailer);
        memcpy(msg + sizes.cbHeader, req, n);
        bufs[0].BufferType = SECBUFFER_STREAM_HEADER;
        bufs[0].pvBuffer = msg;
        bufs[0].cbBuffer = sizes.cbHeader;
        bufs[1].BufferType = SECBUFFER_DATA;
        bufs[1].pvBuffer = msg + sizes.cbHeader;
        bufs[1].cbBuffer = n;
        bufs[2].BufferType = SECBUFFER_STREAM_TRAILER;
        bufs[2].pvBuffer = msg + sizes.cbHeader + n;
        bufs[2].cbBuffer = sizes.cbTrailer;
        bufs[3].BufferType = SECBUFFER_EMPTY;
        bufs[3].pvBuffer = NULL;
        bufs[3].cbBuffer = 0;
        desc.ulVersion = SECBUFFER_VERSION;
        desc.cBuffers = 4;
        desc.pBuffers = bufs;
        ss = EncryptMessage(&hctx, 0, &desc, 0);
        if (ss != SEC_E_OK)
        {
            printf("TLSPROBE FAIL EncryptMessage 0x%08lx\n", ss);
            return 1;
        }
        if (!send_all(s, msg, bufs[0].cbBuffer + bufs[1].cbBuffer + bufs[2].cbBuffer))
        {
            printf("TLSPROBE FAIL send request %d\n", WSAGetLastError());
            return 1;
        }
        free(msg);
    }

    for (;;)
    {
        int i;
        if (used == 0 || ss == SEC_E_INCOMPLETE_MESSAGE)
        {
            n = recv(s, buf + used, size - used, 0);
            if (n <= 0)
                break;
            used += n;
        }
        bufs[0].BufferType = SECBUFFER_DATA;
        bufs[0].pvBuffer = buf;
        bufs[0].cbBuffer = used;
        for (i = 1; i < 4; i++)
        {
            bufs[i].BufferType = SECBUFFER_EMPTY;
            bufs[i].pvBuffer = NULL;
            bufs[i].cbBuffer = 0;
        }
        desc.ulVersion = SECBUFFER_VERSION;
        desc.cBuffers = 4;
        desc.pBuffers = bufs;
        ss = DecryptMessage(&hctx, &desc, 0, NULL);
        if (ss == SEC_E_INCOMPLETE_MESSAGE)
            continue;
        if (ss == SEC_I_CONTEXT_EXPIRED)
            break;
        if (ss != SEC_E_OK && ss != SEC_I_RENEGOTIATE)
        {
            printf("TLSPROBE FAIL DecryptMessage 0x%08lx\n", ss);
            break;
        }
        {
            SecBuffer *data = NULL, *extra = NULL;
            for (i = 1; i < 4; i++)
            {
                if (bufs[i].BufferType == SECBUFFER_DATA)
                    data = &bufs[i];
                if (bufs[i].BufferType == SECBUFFER_EXTRA)
                    extra = &bufs[i];
            }
            if (data && data->cbBuffer)
            {
                if (!status_printed)
                {
                    char line[256];
                    unsigned k = 0;
                    while (k < data->cbBuffer && k < sizeof(line) - 1 && ((char *)data->pvBuffer)[k] != '\r')
                    {
                        line[k] = ((char *)data->pvBuffer)[k];
                        k++;
                    }
                    line[k] = 0;
                    printf("TLSPROBE http status line: %s\n", line);
                    status_printed = 1;
                }
                if (total < 2048)
                {
                    unsigned k = data->cbBuffer;
                    if (k > 2048 - total)
                        k = 2048 - total;
                    fwrite(data->pvBuffer, 1, k, stdout);
                    printf("\n");
                }
                total += data->cbBuffer;
            }
            if (extra && extra->cbBuffer)
            {
                memmove(buf, buf + used - extra->cbBuffer, extra->cbBuffer);
                used = extra->cbBuffer;
            }
            else
                used = 0;
        }
        if (ss == SEC_I_RENEGOTIATE)
        {
            printf("TLSPROBE renegotiate requested\n");
            break;
        }
    }
    printf("TLSPROBE received %ld plaintext bytes\n", total);
    DeleteSecurityContext(&hctx);
    FreeCredentialsHandle(&hcred);
    closesocket(s);
    freeaddrinfo(res);
    printf("TLSPROBE RESULT %s\n", status_printed ? "OK" : "NODATA");
    return status_printed ? 0 : 2;
}

int main(int argc, char **argv)
{
    DWORD protocols = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 2)
    {
        printf("usage: tlsprobe host [port] [path] [tls12]\n");
        return 1;
    }
    if (argc > 4 && !strcmp(argv[4], "tls12"))
        protocols = SP_PROT_TLS1_2_CLIENT;
    return probe(argv[1], argc > 2 ? argv[2] : "443", argc > 3 ? argv[3] : "/", protocols);
}
