#include "device_access.h"
#include "device_access_private.h"
#include "esp_https_server.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "psa/crypto.h"
#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS
#include "mbedtls/private/sha256.h"
#undef MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS
#include "mbedtls/platform_util.h"
#include "mbedtls/constant_time.h"
#include "cJSON.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

extern const unsigned char _binary_device_tls_pem_start[],_binary_device_tls_pem_end[];
extern const unsigned char _binary_device_tls_key_pem_start[],_binary_device_tls_key_pem_end[];
extern const unsigned char _binary_device_ca_pem_start[],_binary_device_ca_pem_end[];
extern const unsigned char _binary_access_html_start[],_binary_access_html_end[];
extern const unsigned char _binary_local_settings_html_start[],_binary_local_settings_html_end[];
static httpd_handle_t secure_server;
typedef struct {httpd_uri_t uri;} route_t;
static route_t routes[56];static unsigned route_count;
static unsigned char salt[16],password_hash[32];
static unsigned credential_iterations=60000;
static nvs_handle_t nv;
typedef struct {char token[65];int64_t until;} session_t;
static session_t sessions[6];
static unsigned failures;static int64_t blocked_until;
static int64_t now(void){return esp_timer_get_time()/1000000;}
static bool equal(const void *a,const void *b,size_t n){return mbedtls_ct_memcmp(a,b,n)==0;}
static esp_err_t json(httpd_req_t *r,const char *status,const char *body){httpd_resp_set_status(r,status);httpd_resp_set_type(r,"application/json");httpd_resp_set_hdr(r,"Cache-Control","no-store");return httpd_resp_sendstr(r,body);}
bool device_access_is_secure(httpd_req_t *r){return r->handle==secure_server;}
/* A subnet check is defense in depth; router port 81 must NEVER be forwarded. */
static bool local_peer(httpd_req_t *r){
 struct sockaddr_storage peer;socklen_t n=sizeof(peer);
 if(getpeername(httpd_req_to_sockfd(r),(struct sockaddr*)&peer,&n))return false;
 uint32_t ip=0;
 if(peer.ss_family==AF_INET)ip=((struct sockaddr_in*)&peer)->sin_addr.s_addr;
 else if(peer.ss_family==AF_INET6){
  const unsigned char *v=(const unsigned char*)&((struct sockaddr_in6*)&peer)->sin6_addr;
  static const unsigned char mapped[12]={0,0,0,0,0,0,0,0,0,0,255,255};
  if(memcmp(v,mapped,12))return false; /* Reject native IPv6 management access. */
  memcpy(&ip,v+12,4);
 }else return false;
 const char *names[]={"WIFI_STA_DEF","WIFI_AP_DEF"};
 for(int i=0;i<2;i++){esp_netif_t *net=esp_netif_get_handle_from_ifkey(names[i]);esp_netif_ip_info_t info;if(net&&esp_netif_get_ip_info(net,&info)==ESP_OK&&info.ip.addr&&info.netmask.addr&&(ip&info.netmask.addr)==(info.ip.addr&info.netmask.addr))return true;}
 return false;
}
static bool origin_ok(httpd_req_t *r){
 char origin[160],host[128],expected[160],site[32];
 if(httpd_req_get_hdr_value_len(r,"Origin")){if(httpd_req_get_hdr_value_str(r,"Origin",origin,sizeof(origin))||httpd_req_get_hdr_value_str(r,"Host",host,sizeof(host)))return false;snprintf(expected,sizeof(expected),"https://%s",host);if(strcmp(origin,expected))return false;}
 if(httpd_req_get_hdr_value_len(r,"Sec-Fetch-Site")){if(httpd_req_get_hdr_value_str(r,"Sec-Fetch-Site",site,sizeof(site))|| (strcmp(site,"same-origin")&&strcmp(site,"none")))return false;}
 return true;
}
static int session(httpd_req_t *r){
 char cookie[256];if(httpd_req_get_hdr_value_str(r,"Cookie",cookie,sizeof(cookie)))return -1;
 char *p=cookie;while(p&&*p){while(*p==' ')p++;if(!strncmp(p,"hp_session=",11)){p+=11;size_t n=strcspn(p,"; ");if(n!=64)return -1;for(int i=0;i<6;i++)if(sessions[i].until>now()&&equal(p,sessions[i].token,64))return i;return -1;}p=strchr(p,';');if(p)p++;}return -1;
}
static cJSON *body(httpd_req_t *r){
 if(r->content_len<2||r->content_len>512)return NULL;
 char type[80];if(httpd_req_get_hdr_value_str(r,"Content-Type",type,sizeof(type))||strncmp(type,"application/json",16))return NULL;
 char text[513];int n=0;while(n<r->content_len){int count=httpd_req_recv(r,text+n,r->content_len-n);if(count<=0)return NULL;n+=count;}text[n]=0;return cJSON_Parse(text);
}
/* The HTTP task waits; the worker yields regularly to acquisition/network/idle-WDT tasks. */
typedef struct {const char *password;const unsigned char *salt;unsigned char *out;SemaphoreHandle_t done;int status;unsigned iterations;} hash_job_t;
/* Use the SDK software SHA-256 contexts for these short repeated HMAC blocks.
 * PSA/hardware dispatch overhead dominates this workload; TLS still retains hardware acceleration.
 * Cache the HMAC inner/outer states instead of rebuilding a MAC for every iteration.
 * Legacy 60,000-iteration credentials are verified and migrated without resetting the password. */
static int cached_pbkdf2(const char *password,const unsigned char *salt_value,unsigned iterations,unsigned char *out){
 mbedtls_sha256_context inner,outer,work;mbedtls_sha256_init(&inner);mbedtls_sha256_init(&outer);mbedtls_sha256_init(&work);
 unsigned char key[64]={0},ipad[64],opad[64],input[20],u[32],digest[32];int e=-1;size_t length=strlen(password);
 if(!iterations)goto cleanup;
 if(length>64){e=mbedtls_sha256((const unsigned char*)password,length,key,0);if(e)goto cleanup;}else memcpy(key,password,length);
 for(int i=0;i<64;i++){ipad[i]=key[i]^0x36;opad[i]=key[i]^0x5c;}
 if((e=mbedtls_sha256_starts(&inner,0))||(e=mbedtls_sha256_update(&inner,ipad,64))||(e=mbedtls_sha256_starts(&outer,0))||(e=mbedtls_sha256_update(&outer,opad,64)))goto cleanup;
 memcpy(input,salt_value,16);memset(input+16,0,4);input[19]=1;int64_t yielded=esp_timer_get_time();
 for(unsigned i=0;i<iterations;i++){
  mbedtls_sha256_clone(&work,&inner);
  if((e=mbedtls_sha256_update(&work,i?u:input,i?32:20))||(e=mbedtls_sha256_finish(&work,digest)))goto cleanup;
  mbedtls_sha256_clone(&work,&outer);
  if((e=mbedtls_sha256_update(&work,digest,32))||(e=mbedtls_sha256_finish(&work,u)))goto cleanup;
  if(!i)memcpy(out,u,32);else for(int k=0;k<32;k++)out[k]^=u[k];
  if((i&31)==0&&esp_timer_get_time()-yielded>=20000){vTaskDelay(1);yielded=esp_timer_get_time();}
 }
 e=0;
cleanup:
 mbedtls_sha256_free(&work);mbedtls_sha256_free(&inner);mbedtls_sha256_free(&outer);mbedtls_platform_zeroize(key,sizeof(key));mbedtls_platform_zeroize(ipad,sizeof(ipad));mbedtls_platform_zeroize(opad,sizeof(opad));mbedtls_platform_zeroize(u,sizeof(u));mbedtls_platform_zeroize(digest,sizeof(digest));return e;
}
static void hash_task(void *arg){
 hash_job_t *job=arg;job->status=cached_pbkdf2(job->password,job->salt,job->iterations,job->out);SemaphoreHandle_t done=job->done;xSemaphoreGive(done);vTaskDelete(NULL);
}
static void password_selftest(void){
 unsigned char result[32];const unsigned char test_salt[]="0123456789abcdef";
 static const unsigned char expected0[32]={0x45,0x36,0x42,0x79,0x16,0xec,0xc4,0xdb,0x17,0xff,0x97,0x02,0xda,0xac,0x1a,0x9a,0x75,0x5f,0xb1,0x7f,0x9a,0x54,0x4e,0xbc,0x4e,0x9d,0xc4,0xce,0x16,0x89,0x11,0x2e};
 ESP_ERROR_CHECK(cached_pbkdf2("password",test_salt,2,result)==0&&equal(result,expected0,32)?ESP_OK:ESP_FAIL);
 static const unsigned char expected1[32]={0x9e,0x66,0xbb,0x66,0x27,0x74,0x24,0xdb,0xef,0x88,0x4f,0xf6,0xd0,0x5a,0x60,0x87,0x99,0x75,0x30,0xe8,0xe5,0x71,0x7f,0xb9,0x38,0x7a,0xc1,0x7b,0x30,0xf7,0x2c,0xd7};
 ESP_ERROR_CHECK(cached_pbkdf2("PPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPP",test_salt,2,result)==0&&equal(result,expected1,32)?ESP_OK:ESP_FAIL);
 mbedtls_platform_zeroize(result,sizeof(result));
}
static int derive_n(const char *p,const unsigned char *s,unsigned char *out,unsigned iterations){
 if(!p||!strlen(p))return PSA_ERROR_INVALID_ARGUMENT;
 hash_job_t job={.password=p,.salt=s,.out=out,.done=xSemaphoreCreateBinary(),.status=PSA_ERROR_GENERIC_ERROR,.iterations=iterations};
 if(!job.done)return PSA_ERROR_INSUFFICIENT_MEMORY;
 if(xTaskCreate(hash_task,"password_hash",4096,&job,tskIDLE_PRIORITY+1,NULL)!=pdPASS){vSemaphoreDelete(job.done);return PSA_ERROR_INSUFFICIENT_MEMORY;}
 xSemaphoreTake(job.done,portMAX_DELAY);vSemaphoreDelete(job.done);return job.status;
}
static bool check_password(const char *p){unsigned char out[32];if(!p||strlen(p)>128)return false;return derive_n(p,salt,out,credential_iterations)==0&&equal(out,password_hash,32);}
static esp_err_t save_password(const char *password){
 unsigned char ns[16],nh[32],record[52];unsigned iterations=HP_PASSWORD_ITERATIONS;esp_fill_random(ns,sizeof(ns));
 if(derive_n(password,ns,nh,iterations))return ESP_FAIL;
 memcpy(record,&iterations,4);memcpy(record+4,ns,16);memcpy(record+20,nh,32);
 esp_err_t e=nvs_set_blob(nv,"creds_v2",record,sizeof(record));if(e==ESP_OK)e=nvs_commit(nv);
 if(e==ESP_OK){memcpy(salt,ns,16);memcpy(password_hash,nh,32);credential_iterations=iterations;}
 mbedtls_platform_zeroize(nh,sizeof(nh));mbedtls_platform_zeroize(record,sizeof(record));return e;
}
static esp_err_t login_page(httpd_req_t *r){httpd_resp_set_type(r,"text/html; charset=utf-8");httpd_resp_set_hdr(r,"Cache-Control","no-store");return httpd_resp_send(r,(const char*)_binary_access_html_start,_binary_access_html_end-_binary_access_html_start-1);}
static esp_err_t login(httpd_req_t *r){
 if(!local_peer(r)||!origin_ok(r))return json(r,"403 Forbidden","{\"error\":\"Local HTTPS access only\"}");
 int64_t t=now();if(t<blocked_until){char b[100];snprintf(b,sizeof(b),"{\"error\":\"locked\",\"retry_after\":%lld}",(long long)(blocked_until-t));return json(r,"429 Too Many Requests",b);}
 cJSON *j=body(r);const cJSON *p=cJSON_GetObjectItem(j,"password");bool ok=cJSON_IsString(p)&&check_password(p->valuestring);if(ok&&credential_iterations!=HP_PASSWORD_ITERATIONS&&save_password(p->valuestring)!=ESP_OK){cJSON_Delete(j);return json(r,"500 Internal Server Error","{\"error\":\"Password migration failed\"}");}cJSON_Delete(j);
 if(!ok){if(++failures>=4){failures=0;blocked_until=now()+30;return json(r,"429 Too Many Requests","{\"error\":\"locked\",\"retry_after\":30}");}return json(r,"401 Unauthorized","{\"error\":\"wrong_password\"}");}
 failures=0;blocked_until=0;int slot=0;for(int i=0;i<6;i++)if(sessions[i].until<sessions[slot].until)slot=i;
 unsigned char random[32];esp_fill_random(random,sizeof(random));for(int i=0;i<32;i++)snprintf(sessions[slot].token+i*2,3,"%02x",random[i]);sessions[slot].until=now()+1800;
 char cookie[180];snprintf(cookie,sizeof(cookie),"hp_session=%s; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=1800",sessions[slot].token);httpd_resp_set_hdr(r,"Set-Cookie",cookie);return json(r,"200 OK","{\"ok\":true}");
}
static bool authorized(httpd_req_t *r){return local_peer(r)&&origin_ok(r)&&session(r)>=0;}
static esp_err_t logout(httpd_req_t *r){if(!authorized(r))return json(r,"401 Unauthorized","{\"error\":\"unauthorized\"}");int i=session(r);if(i>=0)sessions[i].until=0;httpd_resp_set_hdr(r,"Set-Cookie","hp_session=; Path=/; HttpOnly; Secure; SameSite=Strict; Max-Age=0");return json(r,"200 OK","{\"ok\":true}");}
static esp_err_t password_change(httpd_req_t *r){
 if(!authorized(r))return json(r,"401 Unauthorized","{\"error\":\"unauthorized\"}");
 cJSON *j=body(r),*old=cJSON_GetObjectItem(j,"old"),*p=cJSON_GetObjectItem(j,"new");
 if(!cJSON_IsString(old)||!cJSON_IsString(p)||strlen(p->valuestring)<4||strlen(p->valuestring)>128||!check_password(old->valuestring)){cJSON_Delete(j);return json(r,"400 Bad Request","{\"error\":\"Password must be 4-128 characters; current password must match\"}");}
 esp_err_t saved=save_password(p->valuestring);cJSON_Delete(j);if(saved!=ESP_OK)return json(r,"500 Internal Server Error","{\"error\":\"Password save failed\"}");
 memset(sessions,0,sizeof(sessions));failures=0;blocked_until=0;return json(r,"200 OK","{\"ok\":true,\"login_required\":true}");
}
static esp_err_t auth_status(httpd_req_t *r){return authorized(r)?json(r,"200 OK","{\"ok\":true,\"https\":true}"):json(r,"401 Unauthorized","{\"error\":\"unauthorized\"}");}
static esp_err_t guarded(httpd_req_t *r){
 if(!authorized(r)){if(r->method==HTTP_GET&&!strcmp(r->uri,"/")){char host[96]={0};if(httpd_req_get_hdr_value_str(r,"Host",host,sizeof(host))!=ESP_OK)strcpy(host,"192.168.0.9:81");char *port=strstr(host,":81");if(port)*port=0;char location[128];snprintf(location,sizeof(location),"http://%s/",host);httpd_resp_set_status(r,"302 Found");httpd_resp_set_hdr(r,"Location",location);return httpd_resp_sendstr(r,"Перехід до основної панелі");}if(r->method==HTTP_GET&&strcmp(r->uri,"/settings")==0)return local_peer(r)?login_page(r):json(r,"403 Forbidden","{\"error\":\"Local access only\"}");return json(r,"401 Unauthorized","{\"error\":\"HTTPS login required\"}");}
 route_t *route=r->user_ctx;void *ctx=r->user_ctx;r->user_ctx=route->uri.user_ctx;esp_err_t result=route->uri.handler(r);r->user_ctx=ctx;return result;
}
static esp_err_t ca_download(httpd_req_t *r){httpd_resp_set_type(r,"application/x-pem-file");httpd_resp_set_hdr(r,"Content-Disposition","attachment; filename=HeatPump-Local-CA.pem");return httpd_resp_send(r,(const char*)_binary_device_ca_pem_start,_binary_device_ca_pem_end-_binary_device_ca_pem_start-1);}
static esp_err_t public_settings(httpd_req_t *r){
 esp_netif_ip_info_t info={0};const char *names[]={"WIFI_STA_DEF","WIFI_AP_DEF"};
 for(int i=0;i<2;i++){esp_netif_t *net=esp_netif_get_handle_from_ifkey(names[i]);if(net&&esp_netif_get_ip_info(net,&info)==ESP_OK&&info.ip.addr)break;}
 if(!info.ip.addr)return json(r,"503 Service Unavailable","{\"error\":\"Local network address unavailable\"}");
 char url[96];snprintf(url,sizeof(url),"https://" IPSTR ":81/settings",IP2STR(&info.ip));
 httpd_resp_set_type(r,"text/html; charset=utf-8");httpd_resp_set_hdr(r,"Cache-Control","no-store");httpd_resp_set_hdr(r,"X-Frame-Options","DENY");
 const char *p=(const char*)_binary_local_settings_html_start,*end=(const char*)_binary_local_settings_html_end-1,*marker="{{LOCAL_URL}}";
 while(p<end){const char *found=strstr(p,marker);if(!found)break;esp_err_t e=httpd_resp_send_chunk(r,p,found-p);if(e!=ESP_OK)return e;e=httpd_resp_sendstr_chunk(r,url);if(e!=ESP_OK)return e;p=found+strlen(marker);}
 esp_err_t e=httpd_resp_send_chunk(r,p,end-p);return e==ESP_OK?httpd_resp_send_chunk(r,NULL,0):e;
}
void device_access_start(void){
 ESP_ERROR_CHECK(psa_crypto_init()==PSA_SUCCESS?ESP_OK:ESP_FAIL);
 password_selftest();
 ESP_ERROR_CHECK(nvs_open("hp_access",NVS_READWRITE,&nv));unsigned char record[52];size_t n=sizeof(record);
 uint8_t password_revision=0;nvs_get_u8(nv,"pw_revision",&password_revision);
 bool stored=nvs_get_blob(nv,"creds_v2",record,&n)==ESP_OK&&n==52;
 if(!stored){n=sizeof(record);stored=nvs_get_blob(nv,"credentials",record,&n)==ESP_OK&&n==48;}
 if(password_revision==1&&stored){
  size_t offset=n==52?4:0;credential_iterations=60000;if(offset)memcpy(&credential_iterations,record,4);
  ESP_ERROR_CHECK((credential_iterations==60000||credential_iterations==HP_PASSWORD_ITERATIONS)?ESP_OK:ESP_FAIL);
  memcpy(salt,record+offset,16);memcpy(password_hash,record+offset+16,32);
 }else{
  credential_iterations=HP_PASSWORD_ITERATIONS;memcpy(salt,initial_salt,16);memcpy(password_hash,initial_hash,32);memcpy(record,&credential_iterations,4);memcpy(record+4,salt,16);memcpy(record+20,password_hash,32);
  ESP_ERROR_CHECK(nvs_set_blob(nv,"creds_v2",record,sizeof(record)));ESP_ERROR_CHECK(nvs_set_u8(nv,"pw_revision",1));ESP_ERROR_CHECK(nvs_commit(nv));
 }
 httpd_ssl_config_t c=HTTPD_SSL_CONFIG_DEFAULT();c.port_secure=81;c.httpd.ctrl_port=32769;c.httpd.max_uri_handlers=64;c.httpd.stack_size=12288;c.httpd.max_open_sockets=6;c.httpd.lru_purge_enable=true;c.httpd.recv_wait_timeout=5;c.httpd.send_wait_timeout=30;c.tls_handshake_timeout_ms=8000;
 c.servercert=_binary_device_tls_pem_start;c.servercert_len=_binary_device_tls_pem_end-_binary_device_tls_pem_start;c.prvtkey_pem=_binary_device_tls_key_pem_start;c.prvtkey_len=_binary_device_tls_key_pem_end-_binary_device_tls_key_pem_start;
 ESP_ERROR_CHECK(httpd_ssl_start(&secure_server,&c));
 const httpd_uri_t auth[]={ {.uri="/auth/login",.method=HTTP_POST,.handler=login},{.uri="/auth/logout",.method=HTTP_POST,.handler=logout},{.uri="/auth/password",.method=HTTP_POST,.handler=password_change},{.uri="/auth/status",.method=HTTP_GET,.handler=auth_status},{.uri="/login",.method=HTTP_GET,.handler=login_page} };
 for(unsigned i=0;i<sizeof(auth)/sizeof(auth[0]);i++)ESP_ERROR_CHECK(httpd_register_uri_handler(secure_server,&auth[i]));
}
esp_err_t device_access_register(httpd_handle_t pub,const httpd_uri_t *uri){
 if(route_count>=56)return ESP_ERR_NO_MEM;
 route_t *r=&routes[route_count++];r->uri=*uri;httpd_uri_t secure=*uri;secure.handler=guarded;secure.user_ctx=r;ESP_ERROR_CHECK(httpd_register_uri_handler(secure_server,&secure));
 const char *allowed[]={"/","/dashboard.js","/api/status","/api/telemetry","/api/storage","/api/history","/api/dashboard","/api/stream"};
 if(uri->method==HTTP_GET){for(unsigned i=0;i<sizeof(allowed)/sizeof(allowed[0]);i++)if(!strcmp(uri->uri,allowed[i]))return httpd_register_uri_handler(pub,uri);}
 if(!strcmp(uri->uri,"/settings")){httpd_uri_t notice=*uri;notice.handler=public_settings;ESP_ERROR_CHECK(httpd_register_uri_handler(pub,&notice));const httpd_uri_t ca={.uri="/security/ca.pem",.method=HTTP_GET,.handler=ca_download};ESP_ERROR_CHECK(httpd_register_uri_handler(pub,&ca));}
 return ESP_OK;
}
