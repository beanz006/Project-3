#ifndef CHAT_LIST_H
#define CHAT_LIST_H

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>

struct node {
   char username[30];
   int socket;
   struct node *next;
    struct member *peers;
};



/////////////////// USERLIST //////////////////////////

//insert node at the first location
struct node* insertFirstU(struct node *head, int socket, char *username);

//find a node with given username
struct node* findU(struct node *head, char* username);

struct member {
    struct node *user;
    struct member *next;
};

struct room {
    char name[30];
    struct member *members;
    struct room *next;
};

void removeU(struct node **head, struct node *user);
struct node *findSocket(struct node *head, int socket);
struct room *findRoom(struct room *rooms, const char *name);
bool addRoom(struct room **rooms, const char *name);
bool hasMember(const struct member *members, const struct node *user);
bool addMember(struct member **members, struct node *user);
void removeMember(struct member **members, const struct node *user);
void freeRooms(struct room **rooms);

#endif
